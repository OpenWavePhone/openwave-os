%{load:%{_ow_macros}}
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
Name:           openwave-appdeploy
Version:        %{_ow_version}
Release:        %{_ow_release}
Summary:        OpenWave application package manager
License:        MIT
AutoReqProv:    no
Requires:       openwave-platform
Requires:       openwave-filesystem

%description
appdeploy installs, updates and removes applications as signed RPM packages
below /Applications. It is not a daemon: appd runs the privileged helper on
demand and the command-line tool talks to appd. The package carries the
helper, the command-line tool, the library, the RPM and dnf5 runtime that only
appdeploy uses, and the signing keys it trusts. Its state is persistent data
below /var, created by tmpfiles.

%install
cp -a %{_ow_stage}/. %{buildroot}/

%files
%dir %attr(0755,root,root) %{_ow_servicedir com.openwave.appdeploy}
%dir %attr(0755,root,root) %{_ow_servicedir com.openwave.appdeploy}/bin
%attr(0755,root,root) %{_ow_servicedir com.openwave.appdeploy}/bin/appdeploy-helper
%attr(0755,root,root) /usr/bin/appdeploy
%attr(0755,root,root) /usr/lib64/libappdeploy.so.*
%attr(0755,root,root) /usr/lib64/libcurl.so*
%attr(0755,root,root) /usr/lib64/libdnf5.so*
%attr(0755,root,root) /usr/lib64/libfmt.so*
%attr(0755,root,root) /usr/lib64/libjson-c.so*
%attr(0755,root,root) /usr/lib64/libpopt.so*
%attr(0755,root,root) /usr/lib64/librepo.so*
%attr(0755,root,root) /usr/lib64/librpm.so*
%attr(0755,root,root) /usr/lib64/librpmio.so*
%attr(0755,root,root) /usr/lib64/libsolv.so*
%attr(0755,root,root) /usr/lib64/libsolvext.so*
%attr(-,root,root) /usr/lib/rpm
%dir %attr(0755,root,root) /etc/rpm
%attr(0644,root,root) /etc/rpm/macros.appdeploy
%dir %attr(0755,root,root) /etc/appdeploy
%dir %attr(0755,root,root) /etc/appdeploy/keys
%dir %attr(0755,root,root) /etc/appdeploy/keys/application
%dir %attr(0755,root,root) /etc/appdeploy/keys/system
%attr(0644,root,root) /etc/appdeploy/keys/application/openwave-developer.asc
%attr(0644,root,root) /etc/appdeploy/keys/system/openwave-system.asc
%attr(0644,root,root) %{_ow_tmpfilesdir}/com.openwave.appdeploy.conf
