# PPA library source uploads

Prepare the dependency set of an exact released Iris commit. The helper uses
Iris's dependency lock for JDNS and QCA, verifies all three immutable tag
commits, and invokes each release's existing Debian source-package helper.
No private keys, Launchpad credentials, or binary uploads are used in CI.

The current target is Iris 1.6.6, JDNS 3.1.4 and QCA 3.5.0. The workflow
produces separate Noble and Resolute artifacts. It verifies each extracted
source package, distribution, version and changelog. It does not replace
Launchpad's binary builds or check for an existing upload of the same version.

On a Debian/Ubuntu machine, install git, jq, debhelper, dpkg-dev, cmake,
ninja-build and qt6-base-dev. For local signing and uploading also install
devscripts and dput. From the Psi repository root:

```sh
bash packaging/ppa/prepare-libs-source.sh v1.6.6 83b31da798347ccf679d9ab56b3ccae842a9a40e noble '1~ubuntu24.04.1' ppa-noble
bash packaging/ppa/prepare-libs-source.sh v1.6.6 83b31da798347ccf679d9ab56b3ccae842a9a40e resolute '1~ubuntu26.04.1' ppa-resolute
```

Alternatively download the two unsigned source artifacts from the PPA library
source packages workflow. Verify SHA256SUMS.txt in each extracted directory
before signing. Verify that the intended version is not already uploaded in
the target PPA; increase the Debian revision if necessary. Sign the two JDNS
and two QCA source changes with the authorized local key and upload them to
`ppa:psi-plus/libs`. After their binary builds are published for both series,
sign and upload both Iris changes. For example, inside the extracted artifact:

```sh
sha256sum -c SHA256SUMS.txt
debsign jdns/*_source.changes
dput ppa:psi-plus/libs jdns/*_source.changes
debsign qca/*_source.changes
dput ppa:psi-plus/libs qca/*_source.changes
# Once the dependencies are published:
debsign iris/*_source.changes
dput ppa:psi-plus/libs iris/*_source.changes
```

Do not delete existing versions or bypass signature verification.
