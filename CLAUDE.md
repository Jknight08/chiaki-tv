# CLAUDE.md — contexto para trabajar en este fork

Este repo es un **fork de chiaki-ng** (cliente de Remote Play para PS4/PS5) con
parches propios para que la transmisión vaya a **60 fps estables en dos TVs
Android DAEWOO de gama muy baja**. El objetivo del proyecto **no es añadir
features**: es fluidez y cero pérdidas.

## Lee esto antes de tocar nada

1. **`android/TV_BUILD.md`** — historia completa de los parches, perfiles por
   SoC, resultados medidos y cosas que se probaron y **empeoran**. Es la fuente
   de verdad.
2. **`android/TV_OPTIMIZATION_BRIEF.md`** — estado actual, el problema que queda
   (Wi-Fi), cómo medir y el backlog priorizado. **Empieza por aquí.**
3. **`android/REMOTE_PLAY.md`** — acceso remoto con Tailscale (no se mete en la
   APK; se usa la app oficial en el TV + subnet router en casa).
4. **`android/TV10_ANALYSIS.md`** — análisis completo de la validación de tv10
   (2026-12-12): qué se midió, el fallo del pacer, el estado del Wi-Fi y el
   backlog priorizado. Si retomas el proyecto, lee esto después del brief.

## Reglas duras (no las rompas)

- **No** activar `low-latency`, `priority=realtime` ni `operating-rate=120` en
  el decoder: medido, empeora el frame pacing en el MTK.
- **No** volver a SurfaceTexture + GL: se probó y es peor que el surface directo.
- **No** hacer `force-stop` de servicios de Google TV durante el stream: vuelven
  y provocan thrashing; empeora los fps.
- **No** reutilizar la estrategia de un SoC en el otro: **los PTS son opuestos**
  (MTK = reloj real + `frame-rate=60`; Amlogic = PTS sintético y sin
  `frame-rate`/`operating-rate`).
- Mantener el flavor `tv` en **solo `armeabi-v7a`** (los TVs no tienen arm64) y
  la firma con el **keystore debug**, para que las actualizaciones in-place
  conserven las consolas registradas.
- **No** commitear secretos ni datos personales: regist keys, Account ID de PSN,
  PIN de registro, IPs concretas de la casa en código.
- El repo **Cleaner TV** solo se aplica en el TV cuando el dueño lo pide
  explícitamente. No automatizarlo.
- Los cambios de rendimiento se hacen **en la app/TV**, no en el móvil.

## Cómo se compila (obligatorio)

```powershell
cd android
$env:CHIAKI_CXX_DIR = 'C:\chiaki-native-build'   # ruta SIN espacios (OpenSSL)
.\gradlew.bat assembleTvRelease                    # APK de TV (~7 MB)
.\gradlew.bat assemblePhoneRelease                 # APK de móvil (todas las ABIs)
```

`CHIAKI_CXX_DIR` es obligatorio si el repo vive en una ruta con espacios.

## Cómo se mide (resumen)

- fps reales: `dumpsys SurfaceFlinger --latency '<layer BLAST del SurfaceView>'`,
  **columna 1**, descartar `>1e17`, intervalos ≥ 25 ms = vsync perdido.
- decoder/red: `adb logcat -s Chiaki`, líneas `ChiakiMetrics video` (cada 5 s).
- Un stream sano: `submitted == decoded`, `network_frames_lost=0`,
  `queue_dropped=0`, `decode_latency_avg_us` 6–9 ms.

Comandos completos y listos para copiar en `android/TV_OPTIMIZATION_BRIEF.md §6`.

## Trampas del entorno

- `screencap` sale **negro** en el Amlogic: el vídeo va por overlay HWC
  (`composition type=DEVICE`). No es un fallo del stream.
- El APK release **no es debuggeable**: `run-as` no funciona.
- Las **IPs son DHCP** y cambian. Identifica el TV por `ro.product.device`
  (`beomil` = MTK, `alameda` = Amlogic), no por IP.
- ADB del Amlogic: puerto **`_adb-tls-connect._tcp`** (mDNS), no el de pairing ni
  5555 (da `unauthorized`). `adb mdns services` para descubrirlo.
- el repo tiene **submódulos** (`third-party/curl`, `gf-complete`, `jerasure`,
  `nanopb`): clonar con `--recurse-submodules`. `oboe` viene por prefab (AAR),
  no hace falta inicializarlo.

## Licencia

Código derivado de chiaki-ng, GPLv3 / `LicenseRef-AGPL-3.0-only-OpenSSL` según
fichero. Conserva las cabeceras SPDX y `COPYING`.
