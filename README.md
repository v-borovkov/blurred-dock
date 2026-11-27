# Blurred Dock

A lightweight, translucent Wayland dock and 2-in-1 application grid launcher written in pure C and GTK4 (`gtk4-layer-shell`), styled with asymmetric Cairo superellipse geometry and warm orange rim accents.

> **Note:** Blurred Dock is currently in beta. While core file operations and automated tests are in place, please report any compositor-specific quirks or edge cases via GitHub Issues.

![Blurred Files Preview](screenshots/preview.png)

## Features
- **4-Edge Layer-Shell Docking:** Anchor to Bottom, Left, Right, or Top with smooth auto-hide.
- **Live Drag-and-Drop Reordering & Auto-Pinning:** Drag pinned icons to reorder with high-DPI ghost icons and live slot shifting, or drag unpinned running apps across the divider to pin them in place.
- **2-in-1 App Grid Launcher (`Super`):** Built-in frosted superellipse launcher with instant search, smooth top/bottom scroll edge fading, and session controls (Log Out, Restart, Power Off).
- **Wayland Foreign Toplevel Tracking:** Multi-instance grouping, running indicator dots, and window picker popovers.

## Build & Install
```bash
make -j"\$(nproc)"
sudo make install
```

## Run Tests (ASan + UBSan)
```bash
make sanitize && make test
```