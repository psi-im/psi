# Psi &ndash; Qt-based XMPP client

[Website](https://psi-im.org/)
[Downloads](https://psi-im.org/downloads/)
[Sources](https://github.com/psi-im)
[Issue tracker](https://github.com/psi-im/psi/issues)
[Support chat](xmpp:psi@conference.psi-im.org?join)
[Wiki](https://psi-im.org/wiki)
[Dev Wiki](https://github.com/psi-im/psi/wiki)
[Supported XMPP extensions](psi.doap)

## License

This program is licensed under the GNU General Public License. See the [COPYING](https://github.com/psi-im/psi/blob/master/COPYING) file for more information.

## Description

Psi is an XMPP client designed for experienced users. It is highly portable and runs on GNU/Linux, MS Windows, macOS, FreeBSD, NetBSD and Haiku.

User interface of program is very flexible in customization. For example, there are "multi windows" and "all in one" modes, support of different iconsets and themes. Psi supports file sharing and audio/video calls. Psi supports TLS for client connections and end-to-end encryption with OpenPGP, OTR and OMEMO. Optional PQ-OMEMO support is experimental.

Psi's networking and cryptographic functionality uses [Iris](https://github.com/psi-im/iris) and [QCA3 (Qt Cryptographic Architecture 3)](https://psi-im.github.io/qca/), a provider-based cryptography library for Qt. See [QCA3 releases](https://github.com/psi-im/qca/releases) for SDKs and source archives.

## Versions history

See [CHANGELOG](https://github.com/psi-im/psi/blob/master/CHANGELOG) file.

## Installation

For building from source, see the [CMake build guide](Readme-cmake.md) (minimal, all-in-one, AppImage, Windows and macOS DMG profiles) and [INSTALL](INSTALL.md).

GNU/Linux and *BSD users may install [packages](https://github.com/psi-im/psi#packages-and-installers) from official and unofficial repositories, ports, etc.

### Ubuntu (PPA)

Official Psi packages are available from the [Psi PPA](https://launchpad.net/~psi-plus/+archive/ubuntu/ppa). The [shared libraries PPA](https://launchpad.net/~psi-plus/+archive/ubuntu/libs) provides the required libraries, including JDNS, QCA3 and Iris. Enable both PPAs to install Psi and receive updates through APT:

```sh
sudo add-apt-repository ppa:psi-plus/libs
sudo add-apt-repository ppa:psi-plus/ppa
sudo apt update
sudo apt install psi
```

For the rolling Psi+ build, install `psi-plus` from the same two PPAs.
It can coexist with `psi`. The daily job targets Ubuntu 24.04 and 26.04
on amd64 and arm64. APT handles updates for both clients.

Packages are currently built for Ubuntu 24.04 LTS (Noble) and 26.04 LTS (Resolute), on amd64 and arm64. Check the PPA pages for current package availability. For other distributions or Ubuntu releases, see the distribution packages and source build instructions above.

### Other platforms

macOS users may install and update official builds using [Homebrew](https://brew.sh/) cask:

```
brew install --cask psi-plus
```

or download app bundles from [SourceForge](https://github.com/psi-im/psi#packages-and-installers) and install them manually. Program doesn't have embedded mechanism of updates, so in this case users should monitor updates themselves.

Haiku users may install official package from HaikuPorts:

```
pkgman install psi_plus
```

MS Windows users may download official installers and portable builds from [SourceForge](https://github.com/psi-im/psi#packages-and-installers). Program doesn't have embedded mechanism of updates, so users should monitor updates themselves.

## Development

In 2009 a Psi fork named [Psi+](https://github.com/psi-plus) was started. Project purposes were: implementation of new features, writing of patches and plugins for transferring them to upstream. As of 2017 all active Psi+ developers have become official Psi developers and now Psi+ is just a development branch of Psi with rolling release development model.

Users who wants to receive new features and bug fixes very quickly may use Psi+ on daily basis. Users who do not care about new trends and prefer constancy may choose Psi as it uses classical development model and its releases are quite rare.

Currently the development model looks like this:

* Psi versions should look like: `X.Y` (where `X` and `Y` are not digits but numbers).
* Psi+ versions should look like: `X.Y.Z` (where `X`, `Y` and `Z` are not digits but numbers).
* All development of Psi is done in `master` branch of [psi](https://github.com/psi-im/psi) repository and its submodules. Each commit to it increases `Z` part of Psi+ version to one.
* At some point of time new release branch is detouched from `master` branch (for example, `release-1.x`, `release-2.x`, etc.). All new releases (git tags) will be done in it. Necessary changes from `master` branch to stable branches should be cherry-picked or moved manually. Do not forget to [merge release branch](admin/merge_release_to_master.sh) into `master` after adding of new git tags.
* Psi [plugins](https://github.com/psi-im/plugins) are developed separately. Plugins API in guaranteed to be compatible only for git tags. In `master` branches of [psi](https://github.com/psi-im/psi), [plugins](https://github.com/psi-im/plugins) and [psimedia](https://github.com/psi-im/psimedia) repos they may be not in sync during development. Psi+ solves this problem by providing all-in-one tarballs (Psi core + all officially supported plugins and resources), see special repository [psi-plus-snapshots](https://github.com/psi-plus/psi-plus-snapshots).
* All [translations](https://github.com/psi-plus/psi-plus-l10n) are prepared for Psi+ project and are semi-automatically [adapted](https://github.com/psi-im/psi-l10n) for Psi (using special script).

All changes are tested on Continuous Integration services:

* Travis CI: [psi](https://travis-ci.com/github/psi-im/psi), [plugins](https://travis-ci.com/github/psi-im/plugins), [psimedia](https://travis-ci.com/github/psi-im/psimedia), [psi-plus](https://travis-ci.com/github/psi-plus/psi-plus-snapshots).
* Sibuserv CI: [psi](https://sibuserv-ci.org/projects/psi), [plugins](https://sibuserv-ci.org/projects/psi-plugins), [psi-plus](https://sibuserv-ci.org/projects/psi-plus-snapshots), [psimedia](https://sibuserv-ci.org/projects/psimedia).

## Developers

### Lead developers

* 2017-now,  Sergey Ilinykh <<rion4ik@gmail.com>>, Psi and Psi+ projects
* 2010-2017, Sergey Ilinykh <<rion4ik@gmail.com>>, Psi+ project
* 2009-2010, [Justin Karneges](https://jblog.andbit.net/) <<justin@karneges.com>>, Psi project
* 2004-2009, [Kevin Smith](https://doomsong.co.uk/) <<kevin@kismith.co.uk>>, Psi project
* 2001-2004, [Justin Karneges](https://jblog.andbit.net/) <<justin@karneges.com>>, Psi project

### Other contributors

There are a lot of people who were involved into Psi and Psi+ development. Some of them are listed in license headers in source files, some of them might be found only in the history of commits in our git repositories. Also there are [translators](https://github.com/psi-plus/psi-plus-l10n/blob/master/AUTHORS), makers of graphics and just active users. We are thankful to all them!

## How you can help

### Bug reports

If you found a bug please report about it in our [Bug Tracker](https://github.com/psi-im/psi/issues). If you have doubts contact with us in XMPP Conference [psi@conference.psi-im.org](xmpp:psi@conference.psi-im.org?join) (preferable) or in a [Mailing List](https://groups.google.com/forum/#!forum/psi-users).

### Beta testing

As we (intentionally) do not have nor beta versions of Psi, nor daily build builds for it, you are invited to use [Psi+ program](https://github.com/psi-plus) for suggesting and testing of new features, and for reporting about new bugs (if they happen).

### Comments and wishes

We like constructive comments and wishes to functions of program. You may contact with us in XMPP Conference [psi@conference.psi-im.org](xmpp:psi@conference.psi-im.org?join) for discussing of your ideas. Some of them will be drawn up as feature requests in our [Bug Tracker](https://github.com/psi-im/psi/issues).

### Translations

The work of translators is quite routine and boring.
People who do it usually lose interests and their translations become incomplete.
If you see such situation for translation to your native language,
please join to our [translations team](https://explore.transifex.com/tehnick/psi-plus/).
It is extremely welcome!

### Graphics

There are many ways to contribute to the Psi project, if you think you can do a better job with any of the Psi graphics, then go right ahead!
You can create own emoticons and icon packs, see [HOWTO ICONSET](src/tools/iconset/ICONSET-HOWTO.md).

### Programming

Patches are welcome! Contact to Psi+ team if you are working on them.

### Packaging

If you want to prepare personal builds of Psi and/or Psi+ for MS Windows and macOS systems, it is very welcome! We may distribute them via our official projects on SouceForge.net: [psi](https://sourceforge.net/projects/psi/), [psiplus](https://sourceforge.net/projects/psiplus/). Becoming an official maintaner for these systems is more complicated, but also possible.

For GNU/Linux and *BSD systems the situation is quite clear: just update packages (pkgbuilds, ebuild, etc.) in official repositories of your favorite distributions or make a Personal Package Archive (PPA) with them. We will add links to it into our documentation.

### Donations

If you want to donate some money for development of Psi and Psi+ project, it is possible. See related info at official websites. Thanks!

## Main links

* [Psi](https://github.com/psi-im/psi) (sources)
* [Psi translations](https://github.com/psi-im/psi-l10n) (sources)
* [Officially supported plugins](https://github.com/psi-im/plugins) (sources)
* [Multimedia plugin for audio and video calls](https://github.com/psi-im/psimedia) (sources)
* [Extra resources](https://github.com/psi-im/resources) (iconsets, sounds, skins, themes, etc.)
* [Psi+ project](https://psi-im.org/) (official website)
* [Psi+ snapshots](https://github.com/psi-plus/psi-plus-snapshots) (sources)
* [Psi+ translations](https://github.com/psi-plus/psi-plus-l10n) (sources)

## Packages and installers

* [Official builds for Psi releases](https://sourceforge.net/projects/psi/files/) (executables for Windows and macOS)
* [Psi+ installers for Windows](https://sourceforge.net/projects/psiplus/files/Windows/Personal-Builds/KukuRuzo/)
* [Psi+ portable builds for Windows](https://sourceforge.net/projects/psiplus/files/Windows/Personal-Builds/tehnick/)
* [Psi+ builds for Linux](https://sourceforge.net/projects/psiplus/files/Linux/tehnick/) (AppImage)
* [Psi+ builds for macOS](https://sourceforge.net/projects/psiplus/files/macOS/tehnick/)
* [Psi+ package in Haiku](https://depot.haiku-os.org/psi_plus)
* [Official Psi PPA for Ubuntu](https://launchpad.net/~psi-plus/+archive/ubuntu/ppa) (release and pre-release packages; see [installation instructions](#ubuntu-ppa))
* [Official shared libraries PPA](https://launchpad.net/~psi-plus/+archive/ubuntu/libs) (required dependencies)
* [Unofficial PPA for Debian and Ubuntu](http://notesalexp.org/index-old.html)
* [Unofficial PPA for openSUSE](https://software.opensuse.org/package/psi-plus) (daily builds)
* [Unofficial PPA for Fedora](https://copr.fedorainfracloud.org/coprs/valdikss/psi-plus-snapshots/) (outdated)
* [Psi package for Arch Linux](https://archlinux.org/packages/extra/x86_64/psi/)
* [Unofficial Psi+ AUR package](https://aur.archlinux.org/packages/psi-plus)
* [Packages for different Linux distros](https://repology.org/metapackage/psi-plus/versions)

## Extra links

* [Statistics of Psi project on OpenHub](https://www.openhub.net/p/psi)
* [Statistics of Psi+ project on OpenHub](https://www.openhub.net/p/psi-plus)
* [Page on Wikipedia](https://en.wikipedia.org/wiki/Psi_\(instant_messaging_client\))

Have fun!

For call controls, Linux display/window selection and media plugin requirements, see
[Calls and screen sharing](doc/screen-sharing.md).
