
![chiaki-ng Logo](gui/res/chiaking-logo.svg)

# [chiaki-ng](https://streetpea.github.io/chiaki-ng/)

An open source PlayStation remote play project serving as the next-generation of Chiaki with improvements and ongoing support now that the original Chiaki project is in maintenance mode only. [Click here to see the accompanying site for documentation, updates and more](https://streetpea.github.io/chiaki-ng/).

---

## Fork para TV (DAEWOO MT5867 / Amlogic T6D)

Este fork añade parches de rendimiento para que el stream vaya a **60 fps
estables** en dos TVs Android DAEWOO de gama baja (1280x720, 1 GB de RAM), y
acceso remoto con Tailscale.

**Si eres un agente o desarrollador nuevo, lee en este orden:**

1. [`CLAUDE.md`](CLAUDE.md) — reglas duras y mapa del proyecto.
2. [`android/TV_OPTIMIZATION_BRIEF.md`](android/TV_OPTIMIZATION_BRIEF.md) —
   estado actual, problema pendiente, cómo medir y backlog.
3. [`android/TV_BUILD.md`](android/TV_BUILD.md) — parches aplicados, perfiles
   por SoC y resultados medidos.
4. [`android/REMOTE_PLAY.md`](android/REMOTE_PLAY.md) — jugar fuera de casa.

Compilar (requiere NDK 25.2.9519653 y CMake 3.22.1; clonar con
`--recurse-submodules`):

```powershell
cd android
$env:CHIAKI_CXX_DIR = 'C:\chiaki-native-build'
.\gradlew.bat assembleTvRelease
```

## Discord
[chiaki-ng community Discord](https://discord.gg/tAMbRuwXDH)

## Disclaimer
This project is not endorsed or certified by Sony Interactive Entertainment LLC.

Chiaki is a Free and Open Source Software Client for PlayStation 4 and PlayStation 5 Remote Play
for Linux, FreeBSD, OpenBSD, Android, macOS, Windows, Nintendo Switch and potentially even more platforms.
