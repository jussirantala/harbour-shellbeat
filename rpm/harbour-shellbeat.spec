Name:       harbour-shellbeat
Version:    0.5.10
Release:    1
Summary:    Music library and player for local folders and SFTP servers
License:    PolyForm-Noncommercial-1.0.0
URL:        https://github.com/jussirantala/harbour-shellbeat
Source0:    %{name}-%{version}.tar.gz
Requires: qml(Amber.Mpris)
BuildRequires: qt5-qttools-linguist
BuildRequires: pkgconfig(sailfishapp)
BuildRequires: pkgconfig(Qt5Quick)
BuildRequires: pkgconfig(Qt5Multimedia)
BuildRequires: pkgconfig(Qt5Sql)
BuildRequires: pkgconfig(Qt5Network)
BuildRequires: pkgconfig(openssl)
BuildRequires: pkgconfig(zlib)

%description
Browse music from local folders and SFTP servers (MP3, FLAC, M4A, AAC, Ogg, Opus, WAV) by artist and album and play tracks in a native Sailfish UI. libssh2 is linked statically.

%prep
%setup -q

%build
sh 3rdparty/build-libssh2.sh
%qmake5
%make_build

%install
%make_install INSTALL_ROOT=%{buildroot}
strip %{buildroot}%{_bindir}/%{name}

%files
%{_datadir}/%{name}/translations/*.qm
%{_datadir}/%{name}/LICENSE.md
%{_datadir}/%{name}/THIRD-PARTY-NOTICES.md
%{_bindir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/*/apps/%{name}.png
