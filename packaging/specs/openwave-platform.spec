%{load:%{_ow_macros}}
%global debug_package %{nil}
Name:           openwave-platform
Version:        %{_ow_version}
Release:        %{_ow_release}
Summary:        Base runtime components supplied by the system image outside RPM
License:        MIT
BuildArch:      noarch
AutoReqProv:    no
Provides:       /bin/sh

%description
Carries no files. It records which runtime components the system image supplies
today without packaging them (the shell, systemd, D-Bus, Qt and glib). Packages
that need one of them require it through this package, so offline image
composition keeps dependency checking enabled. Remove an entry when the
component becomes a package of its own.

%files
