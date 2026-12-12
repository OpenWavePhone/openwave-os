%{load:%{_ow_macros}}
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
Name:           openwave-filesystem
Version:        %{_ow_version}
Release:        %{_ow_release}
Summary:        OpenWave filesystem hierarchy for native system services
License:        MIT
BuildArch:      noarch
AutoReqProv:    no

%description
Owns the directories shared by the native OpenWave system service packages:
the immutable service tree /System/Services on the system image, the mount
points of the userdata image, the tmpfiles rule that provisions
/Data/System/Services for persistent service data, and the package-managed
extension directories /etc/openwave/identity.d (service identity records read
by identityd) and /etc/openwave/permissions.d (permissions added to permissiond).

%install
mkdir -p %{buildroot}%{_ow_servicesdir} %{buildroot}%{_ow_datadir} %{buildroot}%{_ow_applicationsdir} \
    %{buildroot}/etc/openwave/identity.d %{buildroot}/etc/openwave/permissions.d
cp -a %{_ow_stage}/. %{buildroot}/

%files
%dir %attr(0755,root,root) %{_ow_systemdir}
%dir %attr(0755,root,root) %{_ow_servicesdir}
%dir %attr(0755,root,root) %{_ow_datadir}
%dir %attr(0755,root,root) %{_ow_applicationsdir}
%dir %attr(0755,root,root) /etc/openwave
%dir %attr(0755,root,root) /etc/openwave/identity.d
%dir %attr(0755,root,root) /etc/openwave/permissions.d
%attr(0644,root,root) %{_ow_tmpfilesdir}/openwave-system-data.conf
