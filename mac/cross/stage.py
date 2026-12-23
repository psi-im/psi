"""Extend ci-toolkit's Qt deployment with PsiMedia and the locked GStreamer SDK."""
from pathlib import Path
import plistlib
import shutil
import sys

from deploy import Deployment, copy_binary, commands, LOAD_DYLIB


GST = Path("/Library/Frameworks/GStreamer.framework/Versions/1.0")
SRTP = Path("/src/srtp-sdk")
# mac/gstreamer-elements.txt is exercised by the optional native runtime test.
# Linux cannot execute the SDK's gst-inspect to select providers dynamically.
PROVIDERS = """
coreelements app audioconvert audioresample audiomixer volume level
videoconvertscale videorate playback typefindfunctions jpeg ogg opus
vorbis vpx rtp rtpmanager mulaw osxaudio applemedia webrtcdsp
videoparsersbad libav
""".split()


class PsiDeployment(Deployment):
    def stage_plugins(self):
        super().stage_plugins()
        for provider in PROVIDERS:
            name = f"libgst{provider}.dylib"
            copy_binary(GST / "lib/gstreamer-1.0" / name, self.plugins / "gstreamer" / name)
        for helper in ("bin/gst-inspect-1.0", "libexec/gstreamer-1.0/gst-plugin-scanner"):
            copy_binary(GST / helper, self.contents / "MacOS" / Path(helper).name)
        shutil.copy2("archive/mac/gstreamer-elements.txt", self.contents / "Resources")
        plist = self.contents / "Info.plist"
        info = plistlib.loads(plist.read_bytes())
        info["LSMinimumSystemVersion"] = self.target
        plist.write_bytes(plistlib.dumps(info))

    def resolve(self, dependency):
        name = Path(dependency).name
        if not (self.frameworks / name).exists() and name.endswith(".dylib"):
            for root in (SRTP, GST):
                source = root / "lib" / name
                if source.is_file():
                    return self.stage_dylib(source, name)
        return super().resolve(dependency)

    def check_psi(self, version):
        info = plistlib.loads((self.contents / "Info.plist").read_bytes())
        if info["CFBundleShortVersionString"] != version or info["CFBundleIdentifier"] != "org.psi-im":
            raise ValueError(f"Incorrect Psi bundle identity: {info}")
        for path in ("Resources/licenses/OpenSSL-LICENSE.txt", "PlugIns/psi/libmediaplugin.dylib",
                     "PlugIns/tls/libqopensslbackend.dylib", "Frameworks/libqca3-qt6.3.dylib"):
            if not (self.contents / path).is_file():
                raise ValueError(f"Missing runtime file: {path}")
        for path, names in (("MacOS/Psi", ["libqca3-qt6"]),
                            ("PlugIns/psi/libotrplugin.dylib", ["libqca3-qt6"]),
                            ("PlugIns/crypto/libqca-ossl.dylib", ["libssl.3", "libcrypto.3"])):
            links = [v for cmd, v in commands(self.contents / path, self.arch) if cmd in LOAD_DYLIB]
            if not all(any(name in link for link in links) for name in names):
                raise ValueError(f"Missing dependencies of {path}: {links}")
        for name in ("libssl", "libcrypto"):
            if set(self.contents.rglob(name + "*.dylib")) != {self.frameworks / (name + ".3.dylib")}:
                raise ValueError(f"Unexpected OpenSSL libraries: {name}")


if __name__ == "__main__":
    app, qt, arch, target, tool, version, *options = sys.argv[1:]
    bundle = PsiDeployment(Path(app), Path(qt), arch, target, tool, sqlite=True)
    signed = options == ["--verify-only"]
    if not signed:
        bundle.deploy()
    bundle.audit(signed)
    bundle.check_psi(version)
