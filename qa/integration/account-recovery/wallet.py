"""Minimal KWallet6 D-Bus API for the private session created by restart.py."""
import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib


def method(inputs, output):
    return dbus.service.method("org.kde.KWallet", in_signature=inputs, out_signature=output)


class Wallet(dbus.service.Object):
    entries = {}

    @method("", "s")
    def networkWallet(self):
        return "test"

    @method("sxs", "i")
    def open(self, name, window, app):
        return 1

    @method("isss", "i")
    def entryType(self, handle, folder, key, app):
        return self.entries.get((folder, key), (0, None))[0]

    @method("isss", "s")
    def readPassword(self, handle, folder, key, app):
        return self.entries[folder, key][1]

    @method("isss", "ay")
    def readEntry(self, handle, folder, key, app):
        return self.entries[folder, key][1]

    @method("issss", "i")
    def writePassword(self, handle, folder, key, value, app):
        self.entries[folder, key] = 1, value
        return 0

    @method("issays", "i")
    def writeEntry(self, handle, folder, key, value, app):
        self.entries[folder, key] = 2, value
        return 0

    @method("isss", "i")
    def removeEntry(self, handle, folder, key, app):
        if folder == "psi-xmpp-fast" and self.entries.pop((folder, key), None):
            print("removed", flush=True)
        return 0


if __name__ == "__main__":
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = dbus.service.BusName("org.kde.kwalletd6", bus, do_not_queue=True)
    wallet = Wallet(name, "/modules/kwalletd6")
    print("ready", flush=True)
    GLib.MainLoop().run()
