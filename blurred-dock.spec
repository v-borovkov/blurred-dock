Name:           blurred-dock
Version:        1.0.0
Release:        1%{?dist}
Summary:        Translucent superellipse Wayland dock and 2-in-1 app launcher

License:        GPL-3.0-or-later
URL:            https://github.com
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  pkgconfig(gtk4)
BuildRequires:  pkgconfig(gtk4-layer-shell-0)
BuildRequires:  pkgconfig(gio-unix-2.0)
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  wayland-devel

%description
A translucent superellipse Wayland dock and 2-in-1 application launcher built
with GTK4 and gtk4-layer-shell, featuring live theme synchronization with
Blurred Settings.

%prep
%autosetup

%build
%make_build PREFIX=/usr

%install
%make_install PREFIX=/usr

%files
%license LICENSE
%doc README.md
%{_bindir}/blurred_dock
%{_datadir}/blurred_dock/dock.css
%{_datadir}/applications/blurred_dock.desktop

%changelog
* Thu Nov 26 2026 Blurred Desktop Suite <dev@blurred-desktop.org> - 1.0.0-1
- Initial package with live Blurred Settings theme synchronization
