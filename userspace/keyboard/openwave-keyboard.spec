%{load:%{_ow_macros}}
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
Name:           openwave-keyboard
Version:        %{_ow_version}
Release:        %{_ow_release}
Summary:        OpenWave external keyboard
License:        GPL-3.0-only
AutoReqProv:    no
Requires:       openwave-platform
Requires:       openwave-filesystem
Requires:       openwave-runtime

%description
An external keyboard for the shell: a Qt Virtual Keyboard client that talks the
input-method protocol and sits on the overlay layer through wlr-layer-shell.

%install
cp -a %{_ow_stage}/. %{buildroot}/

%files
%defattr(-,root,root,0755)
%{_ow_servicedir com.openwave.keyboard}
%attr(0644,root,root) %{_ow_unitdir}/com.openwave.keyboard.service
%attr(0644,root,root) %{_ow_presetdir}/50-com.openwave.keyboard.preset

%post
%ow_service_post com.openwave.keyboard.service

%preun
%ow_service_preun com.openwave.keyboard.service
