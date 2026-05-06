---
name: Nexus Command
colors:
  surface: '#081425'
  surface-dim: '#081425'
  surface-bright: '#2f3a4c'
  surface-container-lowest: '#040e1f'
  surface-container-low: '#111c2d'
  surface-container: '#152031'
  surface-container-high: '#1f2a3c'
  surface-container-highest: '#2a3548'
  on-surface: '#d8e3fb'
  on-surface-variant: '#bbcabf'
  inverse-surface: '#d8e3fb'
  inverse-on-surface: '#263143'
  outline: '#86948a'
  outline-variant: '#3c4a42'
  surface-tint: '#4edea3'
  primary: '#4edea3'
  on-primary: '#003824'
  primary-container: '#10b981'
  on-primary-container: '#00422b'
  inverse-primary: '#006c49'
  secondary: '#ffb95f'
  on-secondary: '#472a00'
  secondary-container: '#ee9800'
  on-secondary-container: '#5b3800'
  tertiary: '#ffb3ad'
  on-tertiary: '#68000a'
  tertiary-container: '#ff7a73'
  on-tertiary-container: '#79000e'
  error: '#ffb4ab'
  on-error: '#690005'
  error-container: '#93000a'
  on-error-container: '#ffdad6'
  primary-fixed: '#6ffbbe'
  primary-fixed-dim: '#4edea3'
  on-primary-fixed: '#002113'
  on-primary-fixed-variant: '#005236'
  secondary-fixed: '#ffddb8'
  secondary-fixed-dim: '#ffb95f'
  on-secondary-fixed: '#2a1700'
  on-secondary-fixed-variant: '#653e00'
  tertiary-fixed: '#ffdad7'
  tertiary-fixed-dim: '#ffb3ad'
  on-tertiary-fixed: '#410004'
  on-tertiary-fixed-variant: '#930013'
  background: '#081425'
  on-background: '#d8e3fb'
  surface-variant: '#2a3548'
typography:
  display-lg:
    fontFamily: Inter
    fontSize: 36px
    fontWeight: '700'
    lineHeight: 44px
    letterSpacing: -0.02em
  headline-md:
    fontFamily: Inter
    fontSize: 24px
    fontWeight: '600'
    lineHeight: 32px
    letterSpacing: -0.01em
  title-sm:
    fontFamily: Inter
    fontSize: 18px
    fontWeight: '600'
    lineHeight: 24px
  body-md:
    fontFamily: Inter
    fontSize: 14px
    fontWeight: '400'
    lineHeight: 20px
  body-sm:
    fontFamily: Inter
    fontSize: 12px
    fontWeight: '400'
    lineHeight: 16px
  label-caps:
    fontFamily: Inter
    fontSize: 11px
    fontWeight: '700'
    lineHeight: 12px
    letterSpacing: 0.06em
  data-mono:
    fontFamily: Inter
    fontSize: 14px
    fontWeight: '500'
    lineHeight: 20px
rounded:
  sm: 0.25rem
  DEFAULT: 0.5rem
  md: 0.75rem
  lg: 1rem
  xl: 1.5rem
  full: 9999px
spacing:
  unit: 4px
  xs: 4px
  sm: 8px
  md: 16px
  lg: 24px
  xl: 32px
  gutter: 16px
  margin: 24px
---

## Brand & Style

This design system establishes a high-performance environment for urban infrastructure management. The aesthetic leans into a **Modern Industrial** movement—fusing the precision of aerospace simulation software with the approachability of modern SaaS. The brand personality is authoritative, calm, and predictive, designed to facilitate rapid decision-making without cognitive fatigue.

Visual interest is achieved through layered depth and "glassmorphism" rather than decorative elements. The interface utilizes thin grid overlays and micro-glows to indicate system vitality, creating a sense of a living, breathing digital twin of the city. The overall vibe is "high-tech utility," avoiding the clichés of neon cyberpunk in favor of a sophisticated, data-first professional tool.

## Colors

The palette is anchored by a deep navy foundation to minimize eye strain during long shifts. Logic is baked into the color theory:
- **Base Layer:** Deep Navy (#0B1120) provides the infinite depth of the command center.
- **Surface Layer:** Dark Slate (#1E293B) defines the operational zones and containers.
- **Status Accents:**
    - **Emerald Green (#10B981):** Represents optimal flow and system health.
    - **Amber (#F59E0B):** Signals caution, moderate congestion, or pending alerts.
    - **Ruby Red (#EF4444):** Reserved for emergencies, critical failures, and heavy congestion.
- **UI Accents:** Subtle blue-tints for interactive elements to keep the primary status colors distinct and meaningful.

## Typography

This design system utilizes **Inter** for its exceptional readability in high-density data environments. The typographic hierarchy prioritizes tabular numbers (`tnum`) for data displays to ensure columns of figures align perfectly. 

Labels are frequently set in "Small Caps" with increased letter spacing to provide a technical, "blueprint" feel. Weight is used sparingly to differentiate between static labels and dynamic data values. Line heights are kept tight to maximize information density on single-screen dashboard layouts.

## Layout & Spacing

The design system employs a **12-column fluid grid** system optimized for ultra-wide monitors. A strict 4px baseline rhythm ensures all components align to a technical "grid overlay" aesthetic. 

Layouts should prioritize a "Modular Dashboard" approach where cards are arranged in clusters. High-priority telemetry occupies the top-left, while map-based visualizations occupy the central or right-side focal points. Gutters are kept narrow (16px) to maintain a dense, mission-critical feel.

## Elevation & Depth

Hierarchy is established through **Glassmorphism and Tonal Layering** rather than traditional drop shadows.
- **Level 0 (Base):** Deep Navy background with a subtle 32px square grid overlay in low-opacity slate.
- **Level 1 (Cards):** Dark Slate with 60% opacity and a 20px backdrop blur. Borders are 1px solid slate with 20% opacity.
- **Level 2 (Active Elements):** Elements "glow" from within. Instead of shadows, use inner glows or outer "bloom" effects (0px 0px 8px) matching the element’s status color (e.g., a green glow for a clear road segment).
- **Overlays (Modals):** High-contrast borders with a 40px backdrop blur to isolate the user from the background telemetry.

## Shapes

The shape language balances industrial precision with modern software aesthetics. All primary containers use a **0.5rem (8px)** corner radius to soften the technical density of the data. 

Interactive elements like buttons and chips follow a more aggressive roundedness (rounded-lg or pill-shaped) to make them instantly recognizable as touch/click targets. Graphical elements such as map markers or data nodes should use geometric primitives (circles, hexes) to maintain the simulation software feel.

## Components

- **Buttons:** Primary buttons are ghost-style with high-contrast borders and subtle hover glows. Secondary buttons are low-opacity slate fills.
- **Status Indicators (Pills):** Small, high-contrast badges. Active flow indicators use a "breathing" opacity animation (0.6 to 1.0) to signify real-time data streaming.
- **Data Cards:** Glassmorphic containers with a "header-strip"—a thin 2px top border colored by the relevant status (Green/Amber/Red).
- **Input Fields:** Darker than the card background, using "Inner Shadow" to appear recessed into the surface.
- **Telemetry Lists:** High-density rows with alternating subtle background tints. No dividers; use vertical alignment and spacing to define columns.
- **Map Controls:** Floating pill-shaped button groups, vertically stacked on the right edge of the viewport, using heavy backdrop blurs.
- **Grid Overlay:** A global component that can be toggled; a fine-line mesh that sits between the base layer and the UI cards to emphasize the "simulation" aesthetic.