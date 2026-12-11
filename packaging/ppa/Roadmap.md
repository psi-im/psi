# PPA source package preparation

- [x] Verify released Iris 1.6.6 and its exact JDNS 3.1.4 / QCA 3.5.0 dependency tags.
- [x] Reuse the existing Debian source-package helpers, verify extracted source package metadata, and provide separate unsigned uploads for Noble and Resolute.
- [ ] Verify both CI artifacts and matching upstream tarballs across series.
- [ ] Maintainer signs and uploads JDNS and QCA using the local authorized key; wait for their binary builds, then sign and upload Iris.
