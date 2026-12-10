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
points of the userdata image, and the tmpfiles rule that provisions
/Data/System/Services for persistent service data.

%install
mkdir -p %{buildroot}%{_ow_servicesdir} %{buildroot}%{_ow_datadir} %{buildroot}%{_ow_applicationsdir}
cp -a %{_ow_stage}/. %{buildroot}/

%files
%dir %attr(0755,root,root) %{_ow_systemdir}
%dir %attr(0755,root,root) %{_ow_servicesdir}
%dir %attr(0755,root,root) %{_ow_datadir}
%dir %attr(0755,root,root) %{_ow_applicationsdir}
%attr(0644,root,root) %{_ow_tmpfilesdir}/openwave-system-data.conf
