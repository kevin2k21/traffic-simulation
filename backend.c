#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include "cJSON.h"

#define MAX_ROADS           50
#define MAX_INTERSECTIONS   20
#define MAX_VEHICLES        1000
#define QUEUE_CAPACITY      150
#define SAFE_DISTANCE       10
#define GLOBAL_MAX_SPEED    60
#define MAX_SPAWN_RULES     20

#define MIN_GREEN_TICKS     3
#define MAX_RED_TICKS       20
#define CONGESTION_PENALTY  50.0f

typedef enum { NORMAL = 0, EMERGENCY = 1 } VehicleType;
typedef enum { RED = 0, GREEN = 1, YELLOW = 2 } SignalState;

typedef struct {
    int id;
    int entry_time;
    int source_road;
    int destination_road;
    int max_speed;
    int current_speed;
    VehicleType type;
    int waiting_time;
    int position;
    int current_road;
    int transferred_at_time;
    int active;
    int exit_time;
    int route[MAX_ROADS];
    int route_length;
    int route_index;
} Vehicle;

typedef struct {
    int data[QUEUE_CAPACITY];
    int head;
    int tail;
    int count;
} Queue;

typedef struct {
    int id;
    int capacity;
    int max_speed;
    int congestion_threshold;
    int length;
    int current_vehicle_count;
    int connected_intersection_in;
    int connected_intersection_out;

    int max_queue_observed;
    float congestion_level;
    int total_passed;
    
    int red_wait_ticks;
    int was_congested;
    int was_full;

    Queue vehicle_queue;
} Road;

typedef struct {
    int id;
    int incoming_roads[MAX_ROADS];
    int num_incoming;
    int outgoing_roads[MAX_ROADS];
    int num_outgoing;
    int current_signal_index;
    int timer;
    int current_green_duration; // Adaptive
    int emergency_override;
    int emergency_road;
} Intersection;

typedef struct {
    int source_road;
    int dest_road;
    int weight;
} SpawnRule;

typedef struct {
    int total_vehicles_completed;
    float avg_waiting_time;
    int max_queue_length;
    float congestion_per_road[MAX_ROADS];
    int emergency_vehicles_handled;
    float avg_emergency_response_time;
    int total_emergency_response_sum;
} Metrics;

#define MAX_EVENTS 50
typedef struct {
    char type[32];
    char severity[16];
    int road;
    char message[128];
    int time;
} Event;

static Road          roads[MAX_ROADS];
static Intersection  intersections[MAX_INTERSECTIONS];
static Vehicle       vehicles[MAX_VEHICLES];
static SpawnRule     spawn_rules[MAX_SPAWN_RULES];
static Metrics       metrics;

static Event         event_log[MAX_EVENTS];
static int           event_count = 0;
static int           event_head = 0;

static int num_roads = 0;
static int num_intersections = 0;
static int num_spawn_rules = 0;
static int next_vehicle_id = 1;
static int current_time = 0;
static int total_waiting_sum = 0;

static int   server_fd        = -1;
static int   reset_requested  = 0;
static float user_spawn_rate  = 2.0f;  /* vehicles per second, set via POST /spawn-rate */
static float spawn_accumulator = 0.0f;

static int route_cache[MAX_ROADS][MAX_ROADS][MAX_ROADS];
static int route_cache_lengths[MAX_ROADS][MAX_ROADS];

// Event Logger
void addEvent(const char* type, const char* severity, int road, const char* message) {
    Event* e = &event_log[event_head];
    strncpy(e->type, type, sizeof(e->type)-1);
    strncpy(e->severity, severity, sizeof(e->severity)-1);
    e->road = road;
    strncpy(e->message, message, sizeof(e->message)-1);
    e->time = current_time;
    
    event_head = (event_head + 1) % MAX_EVENTS;
    if(event_count < MAX_EVENTS) event_count++;
}

// Queue Helpers
static void queue_init(Queue *q) { q->head = 0; q->tail = 0; q->count = 0; memset(q->data, -1, sizeof(q->data)); }
static int queue_push(Queue *q, int vid) { if (q->count >= QUEUE_CAPACITY) return 0; q->data[q->tail] = vid; q->tail = (q->tail + 1) % QUEUE_CAPACITY; q->count++; return 1; }
static int queue_peek(const Queue *q) { if (q->count == 0) return -1; return q->data[q->head]; }
static void queue_remove(Queue *q, int vid) { Queue tmp; queue_init(&tmp); for (int i = 0; i < q->count; i++) { int v = q->data[(q->head + i) % QUEUE_CAPACITY]; if (v != vid) queue_push(&tmp, v); } *q = tmp; }
static void queue_push_front(Queue *q, int vid) { if (q->count >= QUEUE_CAPACITY) return; q->head = (q->head - 1 + QUEUE_CAPACITY) % QUEUE_CAPACITY; q->data[q->head] = vid; q->count++; }
static void queue_insert_at(Queue *q, int index, int vid) { if (q->count >= QUEUE_CAPACITY) return; if (index <= 0) { queue_push_front(q, vid); return; } if (index >= q->count) { queue_push(q, vid); return; } Queue tmp; queue_init(&tmp); for (int i = 0; i < q->count; i++) { if (i == index) queue_push(&tmp, vid); queue_push(&tmp, q->data[(q->head + i) % QUEUE_CAPACITY]); } *q = tmp; }

char* readFile(const char* filename) {
    FILE *f = fopen(filename, "rb");
    if(!f) return NULL;
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *string = malloc(fsize + 1);
    fread(string, 1, fsize, f);
    fclose(f);
    string[fsize] = 0;
    return string;
}

// Dijkstra Algorithm
void compute_dijkstra(int source, int dest, int* route_out, int* length_out, int use_dynamic_weights) {
    float dist[MAX_ROADS];
    int prev[MAX_ROADS];
    int visited[MAX_ROADS];
    
    for(int i=0; i<num_roads; i++) {
        dist[i] = 1e9;
        prev[i] = -1;
        visited[i] = 0;
    }
    dist[source] = 0;
    
    for(int count = 0; count < num_roads; count++) {
        float min_dist = 1e9;
        int u = -1;
        for(int i=0; i<num_roads; i++) {
            if(!visited[i] && dist[i] < min_dist) {
                min_dist = dist[i];
                u = i;
            }
        }
        if(u == -1 || u == dest) break;
        visited[u] = 1;
        
        int inter_id = roads[u].connected_intersection_out;
        if(inter_id >= 0 && inter_id < num_intersections) {
            Intersection* inter = &intersections[inter_id];
            for(int j=0; j<inter->num_outgoing; j++) {
                int v = inter->outgoing_roads[j];
                if(!visited[v]) {
                    float cost = roads[v].length;
                    if(use_dynamic_weights && roads[v].congestion_level > 0.6) {
                        cost += roads[v].congestion_level * CONGESTION_PENALTY;
                    }
                    if(dist[u] + cost < dist[v]) {
                        dist[v] = dist[u] + cost;
                        prev[v] = u;
                    }
                }
            }
        }
    }
    
    if(prev[dest] == -1 && source != dest) {
        *length_out = 0;
        return;
    }
    
    int temp_route[MAX_ROADS];
    int len = 0;
    int curr = dest;
    while(curr != -1) {
        temp_route[len++] = curr;
        curr = prev[curr];
    }
    
    for(int i=0; i<len; i++) {
        route_out[i] = temp_route[len - 1 - i];
    }
    *length_out = len;
}

void precompute_static_routes() {
    for(int i=0; i<num_roads; i++) {
        for(int j=0; j<num_roads; j++) {
            compute_dijkstra(i, j, route_cache[i][j], &route_cache_lengths[i][j], 0);
        }
    }
    printf("[INIT] Static routes precomputed.\n");
}

void loadMap(const char* filename) {
    char* json_str = readFile(filename);
    if(!json_str) { printf("Error reading %s\n", filename); exit(1); }
    
    cJSON *json = cJSON_Parse(json_str);
    if(!json) { printf("Error parsing JSON\n"); exit(1); }
    
    cJSON *roads_array = cJSON_GetObjectItem(json, "roads");
    num_roads = cJSON_GetArraySize(roads_array);
    for(int i=0; i<num_roads; i++) {
        cJSON *r = cJSON_GetArrayItem(roads_array, i);
        roads[i].id = cJSON_GetObjectItem(r, "id")->valueint;
        roads[i].capacity = cJSON_GetObjectItem(r, "capacity")->valueint;
        roads[i].max_speed = cJSON_GetObjectItem(r, "max_speed")->valueint;
        roads[i].congestion_threshold = cJSON_GetObjectItem(r, "congestion_threshold")->valueint;
        roads[i].length = cJSON_GetObjectItem(r, "length")->valueint;
        roads[i].connected_intersection_in = cJSON_GetObjectItem(r, "inter_in")->valueint;
        roads[i].connected_intersection_out = cJSON_GetObjectItem(r, "inter_out")->valueint;
        roads[i].current_vehicle_count = 0;
        roads[i].max_queue_observed = 0;
        roads[i].congestion_level = 0.0f;
        roads[i].total_passed = 0;
        roads[i].red_wait_ticks = 0;
        roads[i].was_congested = 0;
        roads[i].was_full = 0;
        queue_init(&roads[i].vehicle_queue);
    }
    
    cJSON *inters = cJSON_GetObjectItem(json, "intersections");
    num_intersections = cJSON_GetArraySize(inters);
    for(int i=0; i<num_intersections; i++) {
        cJSON *in = cJSON_GetArrayItem(inters, i);
        intersections[i].id = cJSON_GetObjectItem(in, "id")->valueint;
        
        cJSON *inc = cJSON_GetObjectItem(in, "incoming");
        intersections[i].num_incoming = cJSON_GetArraySize(inc);
        for(int j=0; j<intersections[i].num_incoming; j++) {
            intersections[i].incoming_roads[j] = cJSON_GetArrayItem(inc, j)->valueint;
        }
        
        cJSON *outg = cJSON_GetObjectItem(in, "outgoing");
        intersections[i].num_outgoing = cJSON_GetArraySize(outg);
        for(int j=0; j<intersections[i].num_outgoing; j++) {
            intersections[i].outgoing_roads[j] = cJSON_GetArrayItem(outg, j)->valueint;
        }
        
        intersections[i].current_signal_index = 0;
        intersections[i].timer = 0;
        intersections[i].current_green_duration = MIN_GREEN_TICKS;
        intersections[i].emergency_override = 0;
        intersections[i].emergency_road = -1;
    }
    
    cJSON *rules = cJSON_GetObjectItem(json, "spawnRules");
    num_spawn_rules = cJSON_GetArraySize(rules);
    for(int i=0; i<num_spawn_rules; i++) {
        cJSON *sr = cJSON_GetArrayItem(rules, i);
        spawn_rules[i].source_road = cJSON_GetObjectItem(sr, "source")->valueint;
        spawn_rules[i].dest_road = cJSON_GetObjectItem(sr, "dest")->valueint;
        spawn_rules[i].weight = cJSON_GetObjectItem(sr, "weight")->valueint;
    }
    
    memset(vehicles, 0, sizeof(vehicles));
    memset(&metrics, 0, sizeof(metrics));
    srand(time(NULL));
    
    cJSON_Delete(json);
    free(json_str);
    
    precompute_static_routes();
    printf("[INIT] Map loaded: %d roads, %d intersections\n", num_roads, num_intersections);
}

// Signal Logic with Queue-Based Adaptive Timing & Starvation Prevention
void updateSignals() {
    for (int i = 0; i < num_intersections; i++) {
        Intersection *inter = &intersections[i];
        
        if (inter->emergency_override > 0) {
            inter->emergency_override--;
            continue;
        }
        
        // Starvation Prevention check
        int forced_switch = -1;
        for(int k=0; k<inter->num_incoming; k++) {
            int rid = inter->incoming_roads[k];
            if(k != inter->current_signal_index) {
                roads[rid].red_wait_ticks++;
                if(roads[rid].red_wait_ticks >= MAX_RED_TICKS && roads[rid].vehicle_queue.count > 0) {
                    forced_switch = k;
                }
            } else {
                roads[rid].red_wait_ticks = 0;
            }
        }
        
        inter->timer++;
        int switch_signal = 0;
        
        if(forced_switch >= 0 && inter->timer >= MIN_GREEN_TICKS) {
            switch_signal = 1;
            inter->current_signal_index = forced_switch;
        } else if (inter->timer >= inter->current_green_duration) {
            switch_signal = 1;
            inter->current_signal_index = (inter->current_signal_index + 1) % inter->num_incoming;
        }
        
        if(switch_signal) {
            inter->timer = 0;
            int new_rid = inter->incoming_roads[inter->current_signal_index];
            roads[new_rid].red_wait_ticks = 0;
            int q_len = roads[new_rid].vehicle_queue.count;
            if(q_len <= 3) inter->current_green_duration = 3;
            else if(q_len <= 8) inter->current_green_duration = 5;
            else inter->current_green_duration = 8;
        }
    }
}

static int road_has_green(int rid) {
    int iid = roads[rid].connected_intersection_out;
    if (iid < 0 || iid >= num_intersections) return 1;
    Intersection *inter = &intersections[iid];
    if (inter->emergency_override > 0) return (inter->emergency_road == rid);
    return (inter->incoming_roads[inter->current_signal_index] == rid);
}

static float traffic_phase_factor() {
    if (current_time <= 60)  return 0.25f;
    if (current_time <= 180) return 0.55f;
    if (current_time <= 360) return 0.80f;
    return 1.0f;
}

// Probabilistic Spawn
void addVehicles() {
    int total_weight = 0;
    for(int i=0; i<num_spawn_rules; i++) total_weight += spawn_rules[i].weight;
    if(total_weight == 0) return;
    
    spawn_accumulator += user_spawn_rate / 10.0f;  /* 10 ticks per second */
    int spawns = (int)spawn_accumulator;
    spawn_accumulator -= (float)spawns;
    int emergency_chance = (user_spawn_rate > 0.0f) ? (int)(user_spawn_rate * 0.7f) : 0;
    int add_emergency = (rand() % 100 < emergency_chance) ? 1 : 0;
    
    for(int a=0; a<spawns + add_emergency; a++) {
        if(next_vehicle_id >= MAX_VEHICLES) break;
        
        int r = rand() % total_weight;
        int rule_idx = 0;
        for(int i=0; i<num_spawn_rules; i++) {
            r -= spawn_rules[i].weight;
            if(r < 0) { rule_idx = i; break; }
        }
        
        int src = spawn_rules[rule_idx].source_road;
        int dst = spawn_rules[rule_idx].dest_road;

        if(route_cache_lengths[src][dst] == 0) continue;
        if(roads[src].current_vehicle_count >= roads[src].capacity) continue;
        
        Vehicle *v = &vehicles[next_vehicle_id - 1];
        v->id = next_vehicle_id++;
        v->entry_time = current_time;
        v->source_road = src;
        v->destination_road = dst;
        float spf = traffic_phase_factor();
        v->max_speed = (int)(roads[src].max_speed * spf);
        if (v->max_speed < 5) v->max_speed = 5;
        v->current_speed = v->max_speed;
        v->waiting_time = 0;
        v->position = 0;
        v->current_road = src;
        v->transferred_at_time = -1;
        v->active = 1;
        v->type = (a == spawns) ? EMERGENCY : NORMAL;
        
        // Cache initial route
        memcpy(v->route, route_cache[src][dst], sizeof(int) * route_cache_lengths[src][dst]);
        v->route_length = route_cache_lengths[src][dst];
        v->route_index = 0;
        
        queue_push(&roads[src].vehicle_queue, v->id);
        roads[src].current_vehicle_count++;
        
        if (v->type == EMERGENCY) {
            char msg[128];
            snprintf(msg, sizeof(msg), "Emergency vehicle %d deployed on Road %d", v->id, src);
            addEvent("emergency", "high", src, msg);
        }
    }
}

void moveVehicles() {
    for (int rid = 0; rid < num_roads; rid++) {
        Road *road = &roads[rid];
        Queue *q = &road->vehicle_queue;
        if (q->count == 0) continue;
        
        int has_green = road_has_green(rid);
        
        for (int qi = 0; qi < q->count; qi++) {
            int vid = q->data[(q->head + qi) % QUEUE_CAPACITY];
            if (vid < 1 || vid > MAX_VEHICLES) continue;
            Vehicle *v = &vehicles[vid - 1];
            if (!v->active) continue;
            
            if (v->transferred_at_time == current_time) continue;
            
            int spd = (v->current_speed > 0) ? v->current_speed : roads[rid].max_speed;
            
            if (qi == 0 && !has_green) {
                int remaining = road->length - v->position;
                if (remaining <= 0) spd = 0;
                else if (spd > remaining) spd = remaining;
            }
            
            if (qi > 0) {
                int front_vid = q->data[(q->head + qi - 1) % QUEUE_CAPACITY];
                Vehicle *front = &vehicles[front_vid - 1];
                int gap = front->position - v->position;
                if (gap <= SAFE_DISTANCE) spd = 0;
                else if (spd > gap - SAFE_DISTANCE) spd = gap - SAFE_DISTANCE;
            }
            
            if (spd <= 0) {
                v->waiting_time++;
                v->current_speed = 0;
                continue;
            }
            
            v->position += spd;
            if (v->position > road->length) v->position = road->length;
            v->current_speed = spd;
            
            if (v->position >= road->length) {
                int removed = 0;
                if (qi == 0 && !has_green) {
                    v->position = road->length;
                    v->current_speed = 0;
                    v->waiting_time++;
                    continue;
                }
                
                if (rid == v->destination_road || v->route_index + 1 >= v->route_length) {
                    v->active = 0;
                    queue_remove(q, vid);
                    road->current_vehicle_count--;
                    removed = 1;
                    road->total_passed++;
                    metrics.total_vehicles_completed++;
                    total_waiting_sum += v->waiting_time;
                    if(v->type == EMERGENCY) {
                        metrics.emergency_vehicles_handled++;
                    }
                } else {
                    int next_rid = v->route[v->route_index + 1];
                    
                    // Dynamic Reroute Check
                    if(roads[next_rid].congestion_level > 0.8) {
                        int saved_route[MAX_ROADS];
                        int saved_length = v->route_length;
                        int saved_index  = v->route_index;
                        memcpy(saved_route, v->route, sizeof(int) * v->route_length);

                        int new_length = 0;
                        compute_dijkstra(rid, v->destination_road, v->route, &new_length, 1);

                        if (new_length > 1) {
                            v->route_length = new_length;
                            v->route_index  = 0;
                            next_rid = v->route[1];
                            static int last_reroute_time[MAX_ROADS];
                            if (last_reroute_time[rid] != current_time) {
                                char msg[128];
                                snprintf(msg, sizeof(msg), "Dynamic routing circumventing Road %d", next_rid);
                                addEvent("reroute", "medium", next_rid, msg);
                                last_reroute_time[rid] = current_time;
                            }
                        } else {
                            memcpy(v->route, saved_route, sizeof(int) * saved_length);
                            v->route_length = saved_length;
                            v->route_index  = saved_index;
                        }
                    }
                    
                    if (roads[next_rid].current_vehicle_count < roads[next_rid].capacity) {
                        queue_remove(q, vid);
                        road->current_vehicle_count--;
                        removed = 1;
                        v->position = 0;
                        v->current_speed = (int)(roads[next_rid].max_speed * traffic_phase_factor());
                        if (v->current_speed < 5) v->current_speed = 5;
                        v->current_road = next_rid;
                        v->transferred_at_time = current_time;
                        v->route_index++;
                        queue_push(&roads[next_rid].vehicle_queue, vid);
                        roads[next_rid].current_vehicle_count++;
                    } else {
                        v->position = road->length;
                        v->current_speed = 0;
                        v->waiting_time++;
                    }
                }
                if (removed) qi--;
            }
        }
    }
}

void enforceSafeDistance() {
    for (int rid = 0; rid < num_roads; rid++) {
        Queue *q = &roads[rid].vehicle_queue;
        if (q->count < 2) continue;
        for (int qi = 1; qi < q->count; qi++) {
            int vid = q->data[(q->head + qi) % QUEUE_CAPACITY];
            int front_vid = q->data[(q->head + qi - 1) % QUEUE_CAPACITY];
            Vehicle *v = &vehicles[vid - 1];
            Vehicle *front = &vehicles[front_vid - 1];
            if (!v->active || !front->active) continue;
            if (v->transferred_at_time == current_time || front->transferred_at_time == current_time) continue;
            if (front->type == EMERGENCY && v->type != EMERGENCY) {
                if (v->current_speed > 0) v->current_speed = 0;
                v->waiting_time++;
                continue;
            }
            int gap = front->position - v->position;
            if (gap < SAFE_DISTANCE && gap >= 0) {
                int new_pos = front->position - SAFE_DISTANCE;
                if (new_pos < 0) new_pos = 0;
                if (v->position > new_pos) v->position = new_pos;
                v->current_speed = 0;
                v->waiting_time++;
            } else if (gap < 0) {
                v->position = (front->position - SAFE_DISTANCE > 0) ? front->position - SAFE_DISTANCE : 0;
                v->current_speed = 0;
                v->waiting_time++;
            }
        }
    }
}

void handleEmergency() {
    for (int rid = 0; rid < num_roads; rid++) {
        Queue *q = &roads[rid].vehicle_queue;
        if (q->count == 0) continue;
        for (int qi = 1; qi < q->count; qi++) {
            int vid = q->data[(q->head + qi) % QUEUE_CAPACITY];
            Vehicle *v = &vehicles[vid - 1];
            if (!v->active || v->type != EMERGENCY) continue;
            
            int target_index = (qi > 0) ? qi - 1 : qi;
            queue_remove(q, vid);
            queue_insert_at(q, target_index, vid);
            
            int boosted = roads[rid].max_speed + (roads[rid].max_speed / 3);
            if (boosted > GLOBAL_MAX_SPEED) boosted = GLOBAL_MAX_SPEED;
            v->current_speed = boosted;
            
            int iid = roads[rid].connected_intersection_out;
            if (iid >= 0 && iid < num_intersections) {
                if (intersections[iid].emergency_override <= 0) {
                    char msg[128];
                    snprintf(msg, sizeof(msg), "Emergency override activated at Intersection I%d for Road R%d", iid, rid);
                    addEvent("emergency", "critical", rid, msg);
                }
                intersections[iid].emergency_override = 3;
                intersections[iid].emergency_road = rid;
            }
            break;
        }
    }
}

void detectSpillback() {
    for (int rid = 0; rid < num_roads; rid++) {
        Road *road = &roads[rid];
        if (road->current_vehicle_count >= road->capacity) {
            if (!road->was_full) {
                char msg[128];
                snprintf(msg, sizeof(msg), "Spillback detected on Road R%d", rid);
                addEvent("spillback", "critical", rid, msg);
                road->was_full = 1;
            }
            int iid = road->connected_intersection_in;
            if (iid >= 0 && iid < num_intersections) {
                Intersection *inter = &intersections[iid];
                for (int ii = 0; ii < inter->num_incoming; ii++) {
                    int upstream_rid = inter->incoming_roads[ii];
                    Queue *uq = &roads[upstream_rid].vehicle_queue;
                    if (uq->count > 0) {
                        int front_vid = queue_peek(uq);
                        Vehicle *fv = &vehicles[front_vid - 1];
                        if (fv->active) { fv->current_speed = 0; fv->waiting_time++; }
                    }
                }
            }
        } else {
            road->was_full = 0;
        }
    }
}

void updateCongestion() {
    for (int rid = 0; rid < num_roads; rid++) {
        Road *road = &roads[rid];
        int count = road->current_vehicle_count;
        road->congestion_level = (float)count / (float)road->capacity;
        
        if (road->congestion_level > 0.8f) {
            if (!road->was_congested) {
                char msg[128];
                snprintf(msg, sizeof(msg), "Road R%d congestion exceeded 80%%", rid);
                addEvent("congestion", "high", rid, msg);
                road->was_congested = 1;
            }
        } else if (road->congestion_level <= 0.6f) {
            road->was_congested = 0;
        }
        
        if (count > road->congestion_threshold) {
            float factor = 1.0f - (road->congestion_level * 0.5f);
            Queue *q = &road->vehicle_queue;
            for (int qi = 0; qi < q->count; qi++) {
                int vid = q->data[(q->head + qi) % QUEUE_CAPACITY];
                Vehicle *v = &vehicles[vid - 1];
                if (!v->active) continue;
                int new_spd = (int)(road->max_speed * factor);
                if (new_spd < 1) new_spd = 1;
                if (v->current_speed > new_spd) v->current_speed = new_spd;
                v->waiting_time++;
            }
        }
    }
}

void writeStateJson() {
    FILE *f = fopen("state.json", "w");
    if(!f) return;
    
    fprintf(f, "{\n  \"time\": %d,\n", current_time);
    fprintf(f, "  \"vehicles\": [\n");
    int first = 1;
    for (int i = 0; i < next_vehicle_id - 1; i++) {
        Vehicle *v = &vehicles[i];
        if (!v->active) continue;
        if (!first) fprintf(f, ",\n");
        fprintf(f, "    { \"id\": %d, \"road\": %d, \"position\": %d, \"speed\": %d, \"type\": \"%s\" }",
            v->id, v->current_road, v->position, v->current_speed, v->type == EMERGENCY ? "emergency" : "normal");
        first = 0;
    }
    fprintf(f, "\n  ],\n  \"signals\": [\n");
    int sfirst = 1;
    for (int i = 0; i < num_intersections; i++) {
        Intersection *inter = &intersections[i];
        for (int ii = 0; ii < inter->num_incoming; ii++) {
            int rid = inter->incoming_roads[ii];
            const char *state = "RED";
            if (inter->emergency_override > 0) state = (inter->emergency_road == rid) ? "GREEN" : "RED";
            else state = (inter->current_signal_index == ii) ? "GREEN" : "RED";
            
            if (!sfirst) fprintf(f, ",\n");
            fprintf(f, "    { \"intersection\": %d, \"road\": %d, \"state\": \"%s\" }", i, rid, state);
            sfirst = 0;
        }
    }
    fprintf(f, "\n  ],\n  \"roads\": [\n");
    for (int i = 0; i < num_roads; i++) {
        if (i > 0) fprintf(f, ",\n");
        fprintf(f, "    { \"id\": %d, \"vehicle_count\": %d, \"congestion_level\": %.2f }",
            i, roads[i].current_vehicle_count, roads[i].congestion_level);
    }
    
    if(metrics.total_vehicles_completed > 0) {
        metrics.avg_waiting_time = (float)total_waiting_sum / metrics.total_vehicles_completed;
    }
    
    fprintf(f, "\n  ],\n  \"events\": [\n");
    int efirst = 1;
    for (int i = 0; i < event_count; i++) {
        int idx = (event_count < MAX_EVENTS) ? i : (event_head + i) % MAX_EVENTS;
        Event *e = &event_log[idx];
        if (!efirst) fprintf(f, ",\n");
        fprintf(f, "    { \"type\": \"%s\", \"severity\": \"%s\", \"road\": %d, \"message\": \"%s\", \"time\": %d }",
                e->type, e->severity, e->road, e->message, e->time);
        efirst = 0;
    }
    
    fprintf(f, "\n  ],\n  \"metrics\": {\n    \"completed\": %d,\n    \"avg_waiting_time\": %.2f,\n    \"emergency_handled\": %d\n  }\n}\n",
        metrics.total_vehicles_completed, metrics.avg_waiting_time, metrics.emergency_vehicles_handled);
    fclose(f);
}

static void reset_simulation() {
    memset(vehicles, 0, sizeof(vehicles));
    memset(&metrics,  0, sizeof(metrics));
    for (int i = 0; i < num_roads; i++) {
        roads[i].current_vehicle_count = 0;
        roads[i].congestion_level      = 0.0f;
        roads[i].total_passed          = 0;
        roads[i].red_wait_ticks        = 0;
        roads[i].was_congested         = 0;
        roads[i].was_full              = 0;
        queue_init(&roads[i].vehicle_queue);
    }
    for (int i = 0; i < num_intersections; i++) {
        intersections[i].current_signal_index   = 0;
        intersections[i].timer                  = 0;
        intersections[i].current_green_duration = MIN_GREEN_TICKS;
        intersections[i].emergency_override     = 0;
        intersections[i].emergency_road         = -1;
    }
    current_time      = 0;
    next_vehicle_id   = 1;
    total_waiting_sum = 0;
    event_count       = 0;
    event_head        = 0;
    spawn_accumulator = 0.0f;
    printf("[RESET] Simulation reset.\n");
}

static void init_http_server() {
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return; }
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in addr = {0};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port        = htons(8080);
    if (bind(server_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        perror("bind"); close(server_fd); server_fd = -1; return;
    }
    listen(server_fd, 16);
    fcntl(server_fd, F_SETFL, O_NONBLOCK);
    printf("[HTTP] Serving on http://localhost:8080\n");
}

static void http_send(int fd, int status, const char* ct, const char* body, int blen) {
    char hdr[1024];
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d OK\r\n"
        "Content-Type: %s\r\n"
        "Content-Length: %d\r\n"
        "Cache-Control: no-cache, no-store, must-revalidate\r\n"
        "Access-Control-Allow-Origin: *\r\n"
        "Access-Control-Allow-Methods: GET,POST,OPTIONS\r\n"
        "Connection: close\r\n\r\n",
        status, ct, blen);
    /* write loop — a single write() may return short on large payloads */
    int sent = 0;
    while (sent < hlen) {
        int n = (int)write(fd, hdr + sent, hlen - sent);
        if (n <= 0) return;
        sent += n;
    }
    sent = 0;
    while (body && sent < blen) {
        int n = (int)write(fd, body + sent, blen - sent);
        if (n <= 0) return;
        sent += n;
    }
    shutdown(fd, SHUT_WR);
}

static const char* mime_type(const char* path) {
    const char* dot = strrchr(path, '.');
    if (!dot) return "text/plain";
    if (strcmp(dot, ".html") == 0) return "text/html";
    if (strcmp(dot, ".css")  == 0) return "text/css";
    if (strcmp(dot, ".js")   == 0) return "application/javascript";
    if (strcmp(dot, ".json") == 0) return "application/json";
    if (strcmp(dot, ".png")  == 0) return "image/png";
    if (strcmp(dot, ".ico")  == 0) return "image/x-icon";
    return "text/plain";
}

static void handle_http_requests() {
    if (server_fd < 0) return;
    for (int i = 0; i < 8; i++) {
        struct sockaddr_in ca; socklen_t cl = sizeof(ca);
        int cfd = accept(server_fd, (struct sockaddr*)&ca, &cl);
        if (cfd < 0) break;

        char buf[4096] = {0};
        read(cfd, buf, sizeof(buf) - 1);
        char method[16] = {0}, path[256] = {0};
        sscanf(buf, "%15s %255s", method, path);

        /* strip query string for route matching; keep pointer for param extraction */
        char route[256];
        strncpy(route, path, sizeof(route) - 1);
        char* qs = strchr(route, '?');
        char* query = qs ? (strchr(path, '?') + 1) : NULL;
        if (qs) *qs = '\0';

        if (strcmp(method, "OPTIONS") == 0) {
            http_send(cfd, 200, "text/plain", "", 0);

        } else if (strcmp(method, "POST") == 0 && strcmp(route, "/reset") == 0) {
            reset_requested = 1;
            const char* ok = "{\"ok\":true}";
            http_send(cfd, 200, "application/json", ok, (int)strlen(ok));

        } else if (strcmp(method, "POST") == 0 && strcmp(route, "/spawn-rate") == 0) {
            float rate = user_spawn_rate;
            if (query) sscanf(query, "rate=%f", &rate);
            if (rate < 0.0f)  rate = 0.0f;
            if (rate > 20.0f) rate = 20.0f;
            user_spawn_rate = rate;
            const char* ok = "{\"ok\":true}";
            http_send(cfd, 200, "application/json", ok, (int)strlen(ok));

        } else if (strcmp(method, "GET") == 0) {
            const char* fname = (strcmp(route, "/") == 0) ? "index.html" : route + 1;
            const char* ct    = mime_type(fname);

            char* content = readFile(fname);
            if (content) {
                http_send(cfd, 200, ct, content, (int)strlen(content));
                free(content);
            } else {
                http_send(cfd, 404, "text/plain", "Not found", 9);
            }
        }
        close(cfd);
    }
}

int main(int argc, char** argv) {
    if(argc < 2) {
        printf("Usage: ./sim <map.json>\n");
        return 1;
    }
    
    loadMap(argv[1]);
    
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "cp %s static_map.json", argv[1]);
    system(cmd);

    init_http_server();
    printf("Simulation running. Writing to state.json continuously...\n");

    while(1) {
        handle_http_requests();
        if (reset_requested) {
            reset_requested = 0;
            reset_simulation();
        }

        current_time++;
        
        updateSignals();
        addVehicles();
        moveVehicles();
        enforceSafeDistance();
        handleEmergency();
        detectSpillback();
        updateCongestion();
        writeStateJson();
        
        usleep(100000); // 100ms
    }
    return 0;
}
