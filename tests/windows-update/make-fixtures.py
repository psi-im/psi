import sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

root = Path(sys.argv[1])
root.mkdir(parents=True, exist_ok=True)
for version, bad in (("8.1", False), ("8.2", True)):
    with ZipFile(root / f"{version}.zip", "w", compression=ZIP_DEFLATED) as archive:
        archive.writestr("Psi/PsiLauncher.exe", b"synthetic launcher")
        for name in ("psi.exe", "PsiUpdater.exe", "Qt6Core.dll"):
            archive.writestr(f"Psi/versions/{version}/Psi/bin/{name}", b"synthetic runtime")
        if bad:
            archive.writestr("Psi/../../escaped.txt", b"must not extract")
