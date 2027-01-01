# Microsoft's shader compiler, run by Wine. It is part of Windows, and of the .NET package it comes from here.
FROM debian:trixie-slim
ARG VERSION=11.0.1
ARG SHA256=3e56c1a0867aa04cbca948b3664fcac5d51275865cd044a45a3fd6ce636ee914
RUN apt-get update && apt-get install -y --no-install-recommends wine wine64 xvfb curl unzip ca-certificates && rm -rf /var/lib/apt/lists/*
RUN name=microsoft.windowsdesktop.app.runtime.win-x64 && curl -fsSL --proto '=https' -o /package.zip https://api.nuget.org/v3-flatcontainer/$name/$VERSION/$name.$VERSION.nupkg \
    && unzip -qj /package.zip runtimes/win-x64/native/D3DCompiler_47_cor3.dll -d /compiler && rm /package.zip && echo "$SHA256  /compiler/D3DCompiler_47_cor3.dll" | sha256sum -c
ENV WINEPREFIX=/wine WINEARCH=win64 WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=" DISPLAY=:9
RUN (Xvfb :9 > /dev/null 2>&1 &) ; timeout 90 wine wineboot -i > /dev/null 2>&1 ; wineserver -w
