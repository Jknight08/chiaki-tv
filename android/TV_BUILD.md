# Build para TV (dos modelos distintos, una sola APK)

APK ya compilado: `app/build/outputs/apk/tv/release/app-tv-release.apk`
(instalado en los TVs como `com.metallic.chiaki`, versionName `1.10.0-tv9`,
versionCode 23)

## Dos TVs, dos perfiles (detectados en runtime)

La misma APK sirve para los dos TVs. El SoC se detecta al inicializar el
decoder (`ro.hardware` / `ro.board.platform`) y en Kotlin (`Build.HARDWARE` /
`Build.BOARD`), y se aplica un perfil distinto:

| | **MediaTek MT5867** (`.104`, `.105`) | **Amlogic T6D** (`.107`) |
|---|---|---|
| Modelo | **DAEWOO AI SMART TV** (`beomil`) | **DAEWOO AI SMART TV** (`alameda`) |
| SoC | MediaTek **MT5867** | **Amlogic T6D** |
| Android | 14 | 14 |
| Panel | 1280x720 @ 60 Hz | 1280x720 @ 60 Hz |
| ABI | armeabi-v7a | armeabi-v7a |
| Red | Wi-Fi 5, 780 Mbps, -32 dBm | Wi-Fi 4 (802.11n 1x1), **72 Mbps máx**, -64 dBm |
| PTS del decoder | **reloj monotónico real** | **sintético** (`frame_seq * 16666 µs`) |
| `frame-rate` / `operating-rate` | **60 / 60** | **NO se envían** |
| Bitrate por defecto | **30 Mbps** | **10 Mbps** (auto) / 15 Mbps (tope) |
| Pacing de salida | no | `releaseOutputBufferAtTime` con vsync propio |
| Resultado | 59.47 fps, 1.06 % drops | **59.0-59.95 fps, 0-1.6 % drops** |

> Las IPs son DHCP y ya han cambiado varias veces: `.107` fue MTK y ahora es
> el Amlogic. El identificador bueno es el SoC, no la IP.

> Si se añade un TV nuevo: mirar `getprop ro.hardware` y
> `getprop ro.board.platform` y decidir a qué perfil se parece. **No aplicar el
> perfil Amlogic a un MTK ni al revés**: las estrategias de PTS son opuestas.

## Perfil real del TV MT5867 (DAEWOO, `.104`/`.105`)

> Confirmado por ADB: `ro.product.model = DAEWOO AI SMART TV`,
> `ro.product.device = beomil`, `ro.board.platform = mt5867`,
> `ro.hardware = mt5867`. **No son Skyworth**: los tres TVs son DAEWOO; el
> que lleva Amlogic T6D es `alameda` (ahora en `.107`).

| Dato | Valor |
|---|---|
| SoC | MediaTek **MT5867** (`t56`), 4x Cortex-A55 hasta 1.45 GHz |
| ABI | **armeabi-v7a únicamente** (sin arm64) — `ro.product.cpu.abilist=armeabi-v7a,armeabi` |
| Android | 14 (SDK 34), `ro.config.low_ram=true` |
| RAM | 954 MB totales (~35 MB libres + 348 MB swap en uso) |
| Panel | **1280x720 @ 60.000004 Hz**, densidad 213, HDR10 + HLG declarados |
| GPU | Mali (`ro.hardware.egl=mali`), OpenGL ES 3.0 |
| Decoder H.264 | `c2.mtk.avc.decoder` (HW), hasta 1920x1088, performance-point 1080p60 |
| Decoder HEVC | `c2.mtk.hevc.decoder` (HW), Main10/HDR10, performance-point 1080p60 |
| Audio Opus | `c2.android.opus.decoder` → **software** (no hay Opus por HW) |
| Red | Wi-Fi 5 (802.11ac), 5 GHz, 780 Mbps, RSSI -32 dBm |

## Cambios aplicados para este TV

1. **`android/app/build.gradle`** — flavor `tv`:
   - `ndk { abiFilters "armeabi-v7a" }`: solo la ABI que los TVs pueden
     ejecutar. APK pasa de ~40 MB (debug, 4 ABIs) a **~7 MB**.
   - `versionCode 23` / `versionName 1.10.0-tv9`.
   - El build `release` se firma con el **keystore debug** para poder actualizar
     in-place sobre la instalación existente (misma firma ⇒ se conservan las
     consolas registradas). Si algún día se configura `chiakiKeystore` en
     `local.properties`, ese keystore tiene prioridad.
   - El flavor `phone` mantiene todas las ABIs y `versionCode 12`.
2. **`common/Preferences.kt`** — defaults según `UI_MODE_TYPE_TELEVISION`:
   - controles en pantalla **off** (no hay táctil), rumble/motion/háptica off;
   - códec por defecto **H.264** (la PS4 solo habla H.264: pedir HEVC cuesta un
     round-trip de negociación extra y el decoder H.264 del MTK es el de menor
     latencia);
   - resolución 720p / 60 fps / **30 Mbps** (el preset de 720p usa 10 Mbps y en
     movimiento se veía blando; la red 5G medida está limpia y la PS4 acepta
     `target_bitrate=30000000`).
3. **`cpp/video-decoder.c`** — **causa raíz del "no va a 60 fps"**:
   - El decoder `c2.mtk.avc.decoder` descartaba ~la mitad de los frames
     (300 entrantes → 160 salientes) sin backpressure (`input_fail=0`,
     `no_render=0`). No era red ni superficie.
   - **PTS**: se enviaba `timestamp_cur++` (+1 µs por frame). El codec usaba ese
     PTS para decidir qué frames "van tarde" y tiraba la mitad. Ahora el PTS es
     `chiaki_time_now_monotonic_us()` (reloj real). Con `+1 µs` vuelve a
     300→162; con PTS real decodifica 299–300/300.
   - **`frame-rate=60` y `operating-rate=60`** en el `AMediaFormat`: sin estas
     pistas el codec asume ~30 fps y descarta para "ir en tiempo real".
   - `low-latency`, `priority` (realtime) y `operating-rate=120` quedan
     **desactivados**: se probaron con el PTS ya corregido y **empeoran** el
     frame pacing (59 → 50 fps en Tekken 7). Este codec MTK ignora el hint de
     low-latency y, al marcarlo como tiempo real, retrasa frames. No volver a
     activarlos.
   - **`max-input-size = 2 MB`**: reserva un buffer de entrada grande para que
     los I-frames no se partan en varios buffers con el mismo PTS. No se observó
     ningún `Sample split`, pero es gratis y evita ese caso patológico.
   - Resultado medido en Tekken 7 con movimiento (12 ventanas de ~2 s):
     **59.47 fps de media, 1.06 % de vsyncs perdidos, 0 cortes > 45 ms**;
     varias ventanas dan 59.94 fps con 0 drops. 299–300/300 decodificados,
     latencia de decode ~10 ms, 0 paquetes perdidos.

## Perfil Amlogic T6D (DAEWOO `alameda`, ahora en `.107`)

Todo lo específico de Amlogic está detrás de `decoder->synthetic_pts` en
`cpp/video-decoder.c`, así que no afecta al MTK.

1. **PTS sintético** (`frame_seq * 16666`). Con el reloj real el decoder de
   Amlogic retenía ~60 frames y los soltaba en ráfagas: la latencia de decode
   medía **967 ms**. Con PTS sintético baja a **7–16 ms**. Es lo contrario del
   MTK, que necesita el reloj real.
2. **Sin `frame-rate` ni `operating-rate`**. En MTK son imprescindibles; en
   Amlogic activan su temporizador interno y descartaban **1 de cada 3 frames**
   (techo exacto de 40 fps, `no present fence for frame N` cada 3 frames).
   Quitándolos: 40.6 → **58.5 fps**.
3. **Pacing de salida**: `AMediaCodec_releaseOutputBufferAtTime` asignando un
   vsync por frame. Con `releaseOutputBuffer` a secas se queda en ~54 fps.
4. **Cola red → decoder** (`FRAME_QUEUE_DEPTH = 8` + `feed_thread`). El callback
   de vídeo corre en el hilo de recepción (takion); si ahí se espera al codec se
   retrasan los ACK y la consola congela la imagen. Ahora solo copia y vuelve.
5. **Bitrate 10 Mbps** por defecto: el enlace es 802.11n 1x1 con 72 Mbps máx y
   a 30 Mbps el buffer se llenaba en escenas complejas.
6. **`ANativeWindow_setBuffersGeometry(1280,720)`** antes de configurar. El
   codec sigue asignando buffers de 1920x1088 (`geomBufferSize`) para un stream
   720p; no se ha conseguido forzar 720p, pero no impide los 58.5 fps.
7. El SoC va a **71–74 °C con throttling desde 65 °C** (`mStatus=1`). La
   temperatura es estable y no correlaciona con los drops.

Servicios de Google TV que reaparecen y consumen CPU
(`launcherx`, `katniss`, `mediashell`, `android.hardware.audio.service-droidlogic`):
matarlos con `force-stop` **empeora** los fps (vuelven y provocan thrashing).
No hacerlo durante el stream.

## Cómo medir el frame pacing (importante)

`dumpsys SurfaceFlinger --latency <layer>` devuelve 3 columnas:

```
refresh_period
frameReadyTime   actualPresentTime   frameReadyTime
```

- **Columna 1 (`actualPresentTime`) es la de presentación real**: sus intervalos
  son múltiplos de 16.67 ms (16.68 / 33.37). Es la que hay que medir.
- Las columnas 0 y 2 son "frame listo" y tienen jitter de 12–21 ms; usarlas da
  fps falsos (56–58 en vez de 59.4). **No medir con la columna 0.**

Un intervalo de 33.37 ms = un vsync sin frame nuevo (drop real).

En el Amlogic la columna 0 usa otro timebase (~6.5e10), así que **no
filtrar por `> 1e11`**: descartar solo los valores `INT64_MAX` (`> 1e17`).

## Optimizaciones aplicadas sin medir en el Amlogic

Todas se pueden revertir de forma independiente:

1. **FEC en `VERBOSE`** (`lib/src/frameprocessor.c`): `attempting FEC` y
   `FEC successful` pasaban por logcat y por el fichero de log en cada FEC. Ahora
   son `CHIAKI_LOGV` (solo con *log verbose* activado). Es lo único que puede
   meter trabajo en el hilo de recepción cuando hay pérdidas.
2. **JNI attach por hilo** (`chiaki-jni.c`): antes cada evento (incluidos los
   rumble, decenas por segundo en juego) hacía `AttachCurrentThread` +
   `DetachCurrentThread`. Ahora el hilo se attacha una vez y se suelta con un
   `pthread_key` cuando termina. Reduce el trabajo del hilo de recepción.
3. **`max-width`/`max-height` en Amlogic — opt-in**:
   ```powershell
   adb shell setprop debug.chiaki.maxgeometry 1   # activar
   adb shell setprop debug.chiaki.maxgeometry 0   # desactivar
   ```
   Pide al codec buffers de 720p en vez de 1920x1088. **Solo se aplica en
   Amlogic** y solo si la propiedad vale `1`.

   **Medido en el T6D (2026-11-29): no sirve.** El codec acepta las claves
   (`max-width/height 1280x720 requested` en el log) y sigue decodificando
   (`decoded_frames=300`, 6.3-6.8 ms), pero **ignora el tamaño**:
   `geomBufferSize` sigue siendo `1920x1088` en SurfaceFlinger. No hay ganancia
   y se deja **desactivado por defecto**.

### Estado de las medidas (Amlogic T6D, 2026-11-29)

Con tv9 y el perfil Amlogic:

| Prueba | Resultado |
|---|---|
| Decoder | `submitted=300, decoded=300`, 5.0-6.8 ms, `queue_dropped=0`, `network_frames_lost=0` |
| fps (6 rondas, escena estática) | **59.0 / 59.47 / 59.47 / 59.94 / 59.94 / 59.95**, 0-1.6 % vsyncs perdidos |
| Home → volver | EOS → output thread exit → recreate, **IDR en 161 ms**, sin ANR, sin "already in use" |
| Overlay de ajustes (`com.gathin.tvhome`) | **no roba el foco**: el stream no se entera |
| `maxgeometry=1` | ignorado por el codec (`geomBufferSize` sigue 1920x1088) |

Antes de estabilizarse hubo rondas de **53-55 fps con 11 % de vsyncs perdidos**
justo después del reenganche de Home, con picos de 133-200 ms. Coincide con
presión de memoria extrema: `MemFree` ~45 MB de 993 MB y **635 MB de swap en uso
de 745 MB**, con 390 tareas. Los mayores consumidores son apps de Google que no
hacen falta para jugar:

```
129 MB  com.google.android.youtube.tv
126 MB  com.google.android.apps.tv.launcherx
111 MB  com.google.android.katniss:search   (+85 MB interactor)
105 MB  com.google.android.gms
 95 MB  com.android.vending                  (+89 MB background)
 94 MB  com.google.android.inputmethod.latin
 88 MB  com.google.android.youtube.tv.recommendations
```

Es un problema de **presentación/memoria**, no de decode: el decoder entrega
300/300 a 6 ms. La palanca real en este TV es liberar memoria (repo *Cleaner TV*)
y, si se juega en remoto, bajar bitrate.

## Ciclo de vida de la superficie en TV (arreglado en tv8)

El stream puede perder la superficie por dos caminos distintos:

| Acción | Superficie | Sesión | Qué hace la app |
|---|---|---|---|
| Overlay de ajustes del TV (`com.gathin.tvhome/.QuickSettingsActivity`) | **se conserva** | sigue viva | `onPause` no cierra nada; al volver el vídeo continúa sin tocar el decoder |
| Home | **se destruye** | sigue viva (3 min) | el decoder se cierra y se recrea al volver |

Cambios:

1. **Deadlock al perder la superficie** (`set_surface(NULL)` hacía `return` con
   `codec_mutex` tomado y `kill_decoder()` hacía `join` del output thread, que
   necesita ese mutex). Antes, pulsar Home congelaba el hilo principal (ANR
   latente). Ahora el log muestra, en orden:
   `Video Decoder sending EOS buffer` → `Output Thread exiting` →
   `Decoder shut down after surface was removed`.
2. **`kill_decoder()`**: `join` sin el mutex y **en las dos ramas** (antes, si
   fallaba `dequeueInputBuffer`, se borraba el codec con el hilo dentro), y se
   libera `ANativeWindow` (antes se fugaba una referencia por ciclo).
3. **SPS/PPS + IDR al recrear el codec**: sin esto la imagen quedaba **negra**
   al volver de Home (el codec nuevo recibía P-frames sin referencias y la
   consola podía tardar minutos en mandar un IDR). Ahora:
   `Stored video header (SPS/PPS) 40 B` → `Re-injected video header (40 B)` →
   `requesting IDR frame` → `Received IDR frame, resuming decode`.
   Medido: **IDR en 162 ms**.
4. **Reenganche desde el launcher** (`session/ActiveStream.kt`): al salir con
   Home, el launcher relanza `MainActivity` encima del `StreamActivity` vivo.
   Antes, tocar la consola lanzaba una **segunda** sesión y la PS4 respondía
   `Remote Play on Console is already in use`. Ahora `MainActivity` detecta la
   sesión viva y vuelve al `StreamActivity` existente
   (`FLAG_ACTIVITY_REORDER_TO_FRONT`). No hay reconexión ni diálogo.
5. **`StreamViewModel.onCleared()`** cierra la sesión de verdad (antes
   `_session` nunca se asignaba y la consola se quedaba transmitiendo sin
   interfaz que la recuperara).
6. **Audio** (`audio-decoder.c`): al agotar el timeout de `dequeueInputBuffer`
   se salía con `return` sin soltar `codec_mutex`; con la CPU del Amlogic
   saturada eso colgaba el siguiente `set_surface`.

Medido en la .107 tras overlay + Home + reenganche:
**59.94 fps, 0 vsyncs perdidos, max 16.7 ms, 300/300 frames, decode 8.8 ms,
0 paquetes perdidos, cola vacía**.

## Acceso remoto (fuera de casa)

Guía completa en **`REMOTE_PLAY.md`**: Tailscale en el TV + *subnet router*
en casa, consola añadida a mano por IP y verificación del camino
(`direct` vs `DERP`).

Desde **tv9** la app detecta sola si la consola está fuera de la red local
(`Preferences.isHostOnLocalNetwork`, comparando con las subredes de todas las
interfaces):

- En casa: perfil normal (30 Mbps en MTK, 15 Mbps en Amlogic).
- Fuera: el bitrate *Auto* se limita a **12 Mbps** (el enlace de subida de
  casa es el techo) y se avisa con un toast
  `Remote console: bitrate limited to 12 Mbps`.
- Un bitrate fijado a mano no se toca, solo se avisa por log si supera
  12000 kbps.

Log: `adb logcat -s ChiakiPreferences`.

## Otros cambios en la app

1. **`stream/StreamActivity.kt`** — no se activa `setSustainedPerformanceMode`
   en TV: en un SoC de 4x A55 limita el clock sostenido y quita el margen de
   burst que necesita el hilo de UI mientras decodifica.
2. **Navegación con mando** — `item_display_host.xml` ahora es `focusable` +
   `clickable` con anillo de foco (`drawable/host_item_foreground.xml`), y
   long-press en la tarjeta abre el menú de overflow (wakeup/editar/borrar).

## Microcortes fuertes (memoria/swap)

El TV tiene solo **954 MB de RAM** y 716 MB de swap en eMMC. Con apps de fondo
(Netflix, Spotify, YouTube, Play Store, GMS) el sistema llega a `MemFree` ~37 MB
y >330 MB de swap en uso, con `pgmajfault`/`allocstall` altos: eso produce
microcortes de cientos de ms que no aparecen en las métricas del decoder.

Antes de culpar al stream, liberar memoria:

```
adb -s <ip>:5555 shell "am force-stop com.netflix.ninja; am force-stop com.spotify.tv.android; am force-stop com.google.android.youtube.tv.recommendations; am force-stop com.android.vending; am force-stop com.google.android.apps.mediashell; am kill-all"
```

Medido: `MemFree` 37 → 163 MB, `SwapFree` 396 → 525 MB y los cortes >45 ms
desaparecen (hueco máximo 36 ms). Si vuelven a aparecer, reiniciar el TV
(limpia el swap) y no dejar apps abiertas.

Nota: `loadavg` ~55 con ~53 procesos en estado `D` es **normal** en este SoC;
son hilos del driver del TV (DMX, VDEC, HDMI Rx, sintonizador) esperando
hardware, no contención real de CPU.

## tv10 (2026-12-12): audio fuera del hilo de red y lección del pacer

`1.10.0-tv10` (`versionCode 24`) movió el decodificador de audio (Opus) a su
propio hilo, con cola de 16 frames, y añadió un jitter buffer de 20–60 ms en
`audio-output.cpp`. Medido en el T6D con 6 rondas de 2 s:

- **Audio**: `underflow=0`, `rebuffer=0` y `level_bytes` 4.3–9.2 KB (antes
  `underflow=181` por ventana). El arranque puede marcar `underflow=1 /
  rebuffer=1` una sola vez: es el prebuffer inicial, no un fallo.
- **Decoder**: 300/300, 5.4–10 ms, `queue_dropped=0`, `network_frames_lost=0`
  salvo los 3–8 frames que pierde el Wi-Fi de vez en cuando (RSSI −66 dBm).

El pacer Amlogic que traía tv10 usaba **medio vsync de adelanto (8.3 ms)**. Es
una regresión: con ese margen el frame llega justo al vsync del compositor, no
se libera el buffer a tiempo y el codec entra en ráfagas. Medido con la misma
build y el mismo TV:

| `pacer_lead_us` | fps | vsyncs perdidos | `out_burst` |
|---|---|---|---|
| 8333 | 36–47 | 25–55 % | 30–90 |
| 12500 | 58.1–59.9 | 0–3.2 % | 1–4 |
| **16666** | **59.94** | **0/126** | **1–2** |

`pacer_drain_frames` vuelve a 0 (con 60 aparecían rondas de 58.5 fps y huecos
de 50 ms): recortar un vsync hace que el frame siguiente llegue antes de
tiempo y se pierda otro. Las tres propiedades se pueden cambiar en caliente con
`setprop debug.chiaki.pacer_*` antes de conectar.

Otras dos cosas aprendidas midiendo:

- Instalar un APK deja al TV con dexopt/escaneo en segundo plano y el stream
  baja a 35–55 fps durante varios minutos. **Reiniciar el TV antes de medir.**
- Este TV vuelve solo al launcher tras un rato sin input (`gathin.tvhome`);
  para medidas largas, desactivar el apagado de pantalla con
  `settings put system screen_off_timeout 2147483647` y no tocar el mando.

Regresión de tv10: Home → volver pide IDR y reanuda en ~400 ms desde que se
crea el decoder; BACK cierra en ~380–400 ms con `Stop JNI Session` →
`Audio Decoder sending EOS buffer` → `JNI Session has quit`, sin cuelgues en
3 reconexiones seguidas.

## Límite de calidad del hardware

La PS4 base (no Pro) **no puede dar más que 720p H.264**: `lib/src/ctrl.c` fuerza
un downgrade a 720p para consolas regulares, y HEVC/HDR solo existe en PS5. Con
el panel del TV a 1280x720 y mapeo 1:1, **720p60 H.264 es el techo real** de
esta combinación consola+TV.

Bitrate por TV: **30 Mbps en el MTK** (Wi-Fi 5 con 780 Mbps de enlace) y
**10 Mbps en el Amlogic** (802.11n 1x1 con 72 Mbps máx). El bitrate solo sube en
contenido en movimiento (VBR): un menú estático usa <1 Mbps, un juego usa hasta
el máximo configurado.

## Nitidez

El surface y el panel son ambos **1280x720**, con el layer en
`geomLayerBounds=[0,0,1280,720]`: mapeo 1:1, la app no escala nada. Si la imagen
se ve blanda pese a eso, es el **procesado de imagen del TV** (nitidez baja,
reducción de ruido/MPEG NR). Ajustar con el mando: modo de imagen **Juego/PC**,
nitidez a la mitad, NR y contraste dinámico **off**. El TV no expone estas claves
por ADB (`settings list system/secure` no tiene claves de imagen).

`screencap` funciona con `adb exec-out screencap -p` (antes devolvía 0 bytes con
redirección normal de PowerShell): sirve para capturar el framebuffer y comparar
con lo que muestra el panel.

## Recompilar

Hay **dos flavors** en `app/build.gradle`; el código es el mismo, solo cambia la
configuración de empaquetado:

| Comando | APK | ABI | Versión |
|---|---|---|---|
| `.\gradlew.bat assembleTvRelease` | `app/build/outputs/apk/tv/release/app-tv-release.apk` | solo `armeabi-v7a` | `23 / 1.10.0-tv9` |
| `.\gradlew.bat assemblePhoneRelease` | `app/build/outputs/apk/phone/release/app-phone-release.apk` | todas | `12 / <chiakiVersion>` |

```powershell
cd "C:\Users\JK\Desktop\CHIAKI Codigo\chiaki-ng\android"
$env:CHIAKI_CXX_DIR = 'C:\chiaki-native-build'   # ruta sin espacios (OpenSSL usa GNU make)
.\gradlew.bat assembleTvRelease

# El TV se descubre por mDNS; la IP y el puerto cambian (DHCP + puerto aleatorio).
adb mdns services                                  # buscar _adb-tls-connect._tcp
adb connect 192.168.1.110:41781                    # ejemplo; usar el que salga
adb install -r app\build\outputs\apk\tv\release\app-tv-release.apk
```

> En el Amlogic, `:5555` da `unauthorized`: hay que usar el puerto de
> `_adb-tls-connect._tcp`. Si el PC es nuevo, aceptar la huella RSA en el TV.

Requisitos en un PC nuevo: **JDK 17**, Android SDK 34, **NDK 25.2.9519653**,
**CMake 3.22.1** y clonar con `--recurse-submodules`. La primera compilación
descarga OpenSSL/json-c/miniupnpc (necesita red) y tarda bastante.

`assembleRelease` a secas compila **los dos** flavors.

**Ojo con la firma**: el `release` usa el keystore debug salvo que definas
`chiakiKeystore` en `local.properties`. Eso vale para el TV (así las
actualizaciones in-place conservan las consolas registradas), pero si algún día
configuras el keystore real para publicar en Google Play, el APK de TV cambiaría
de certificado y **habría que desinstalar/reinstalar** en los TVs (perdiendo el
registro de la PS4). Si eso pasa, mover `signingConfig` al flavor `tv` para
forzar el keystore debug.

`CHIAKI_CXX_DIR` es obligatorio: el proyecto vive bajo una ruta con espacio
(`CHIAKI Codigo`) y el OpenSSL empaquetado falla con espacios en la ruta.

## Para volver a un APK multi-ABI (móvil)

Ya no hace falta tocar nada: usa el flavor `phone`
(`.\gradlew.bat assemblePhoneRelease`).
