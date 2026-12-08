# XEP-0301 in Psi

Psi uses the Iris XEP-0301 sender, receiver and stanza handling. Iris owns the
protocol and XML tests. Psi's `rtt_widget` test covers sharing and transport policy,
draft presentation, and cancellation of queued sends. See [INTEGRATION.md](INTEGRATION.md)
for the native integration and StanzaJS interoperability procedure.

Configure the normal Psi build with `-DBUILD_TESTING=ON`, then build
`rtt_widget_test` and run `ctest --output-on-failure -R "^rtt_widget$"` from the
build directory. Enable `-DRTT_BUILD_INTEROP_DRIVER=ON` with bundled Iris to build
the optional StanzaJS test driver. See [XEP-0301](https://xmpp.org/extensions/xep-0301.html)
and [Psi issue #559](https://github.com/psi-im/psi/issues/559).
