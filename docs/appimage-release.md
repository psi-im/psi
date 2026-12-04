# Linux AppImage releases

The AppImage workflow builds the current Qt6 application and the locked
dependencies on Ubuntu 24.04 x86_64 using the existing CPack AppImage generator
(CMake 4.2 or newer). It uses a fixed CMake, appimagetool and type-2 runtime
version, checks the extracted image and runs the packaged application with
an isolated profile.

For an existing approved release, create `release-appimage/<tag>` at the
reviewed current master SHA, for example `release-appimage/1.6_b2`.
The branch creation event starts packaging and, after smoke checks, attaches
the AppImage, its checksum and source provenance to the existing release.
Manual dispatch supports a build-only run or explicit publication. Pull
requests build the image but never publish.

For 1.6_b2 only, the source is the immediate child of the original release
commit, 707acc8799811a8cf2bb4a029f2d162bcfdf8a19. It changes only the two
AppImage packaging modules. The original tag and Windows release assets
remain unchanged. Later releases build the exact tagged source. Never move
a release tag or overwrite an existing AppImage with different bytes.
Check the workflow and all published asset names before reporting completion.
