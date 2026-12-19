# escape=`
# Do not install Psi, QCA, JDNS, Iris or Psi plugins in this image.
ARG BASE_IMAGE
FROM ${BASE_IMAGE}

SHELL ["powershell.exe", "-NoLogo", "-NoProfile", "-Command", "$ErrorActionPreference = 'Stop'; $ProgressPreference = 'SilentlyContinue';"]

ARG MSYS2_INSTALLER_URL
ARG MSYS2_INSTALLER_SHA256
RUN if ($env:MSYS2_INSTALLER_SHA256 -notmatch '^[0-9a-f]{64}$') { throw 'Installer digest is required' }; `
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12; `
    Invoke-WebRequest -UseBasicParsing -Uri $env:MSYS2_INSTALLER_URL -OutFile C:\msys2.exe; `
    if ((Get-FileHash C:\msys2.exe -Algorithm SHA256).Hash -ne $env:MSYS2_INSTALLER_SHA256) { throw 'MSYS2 installer SHA256 mismatch' }; `
    $p = Start-Process -FilePath C:\msys2.exe -ArgumentList '-y','-oC:\' -Wait -PassThru; `
    if ($p.ExitCode -ne 0) { exit $p.ExitCode }; `
    Remove-Item C:\msys2.exe

ENV MSYSTEM=MINGW64 CHERE_INVOKING=yes MSYS2_PATH_TYPE=minimal
# MSYS2 requires a new shell after upgrading the core runtime.
RUN C:\msys64\usr\bin\bash.exe -lc 'true'; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }; `
    C:\msys64\usr\bin\bash.exe -lc 'pacman --noconfirm -Syuu'; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }; `
    C:\msys64\usr\bin\bash.exe -lc 'pacman --noconfirm -Syuu'; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

COPY install-msys2-mingw64-qt5.sh C:/legacy/install-archived.sh
COPY install.sh smoke.sh qca-smoke.sh C:/legacy/
ARG QTKEYCHAIN_TAG
ARG QTKEYCHAIN_COMMIT
RUN C:\msys64\usr\bin\bash.exe -lc 'bash /c/legacy/install.sh'; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

WORKDIR C:/work
CMD ["C:\\msys64\\usr\\bin\\bash.exe", "-lc", "bash /c/legacy/smoke.sh"]
