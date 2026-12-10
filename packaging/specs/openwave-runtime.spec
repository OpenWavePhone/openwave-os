%{load:%{_ow_macros}}
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
Name:           openwave-runtime
Version:        %{_ow_version}
Release:        %{_ow_release}
Summary:        OpenWave service identity registrar and boot helpers
License:        MIT
AutoReqProv:    no
Requires:       openwave-platform
Requires:       openwave-filesystem

%description
openwave-identityd and its client register-service-identity bind a supervised
native service to its executable, unit and cgroup. openwave-wait-dbus is the
readiness helper used by service units.

%install
cp -a %{_ow_stage}/. %{buildroot}/

%files
%attr(0755,root,root) %{_ow_servicesdir}/openwave-identityd
%attr(0755,root,root) %{_ow_servicesdir}/openwave-register-service-identity
%attr(0755,root,root) %{_ow_servicesdir}/openwave-wait-dbus
%attr(0644,root,root) %{_ow_unitdir}/openwave-identityd.service
%attr(0644,root,root) %{_ow_unitdir}/openwave-identityd.socket
%attr(0644,root,root) %{_ow_presetdir}/50-openwave-identityd.preset

%post
%ow_service_post openwave-identityd.socket

%preun
%ow_service_preun openwave-identityd.socket openwave-identityd.service

%postun
%ow_service_postun
