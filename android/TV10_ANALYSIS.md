# Análisis de la validación de tv10 — 2026-12-12

> Documento de traspaso para el siguiente agente. Responde a: **¿en qué estado
> está tv10, qué se ha medido de verdad y qué queda?** Complementa a
> `TV_OPTIMIZATION_BRIEF.md` (estado y backlog) y `TV_BUILD.md` (historia de los
> parches). Todo lo que sigue está medido en el Amlogic T6D salvo donde se diga.

---

## 1. Resumen ejecutivo

- El dueño pidió **60 fps estables, sin pérdida de paquetes ni microcortes** en
  dos TVs DAEWOO muy justos, por Wi-Fi 5 GHz, en local y en remoto.
- `tv10` (`f53218a`) llegó **sin compilar ni medir**. Se compiló, se midió y se
  encontró **una regresión grave del pacer Amlogic**: con 8.3 ms de adelanto el
  T6D caía a **36–47 fps**. Corregido en `66882d9` (adelanto de un vsync entero
  y `drain 0`). Publicado como release **v1.10.0-tv10**.
- Lo bueno de tv10 se confirma: **audio `underflow=0` y `rebuffer=0`** (antes
  `underflow=181` por ventana), decoder 300/300 y sin `setpriority` fallidos.
- Estado actual: **59.94 fps y 0 vsyncs perdidos** mientras la red no pierda
  paquetes. Los únicos fallos que quedan vienen del **Wi-Fi a −66 dBm**
  (`FEC failed`, 1–8 frames perdidos por ventana, algún hueco de 33–133 ms).
- Sin medir todavía: **juego real de 3 minutos** (es el criterio de éxito del
  brief), **MTK con tv10**, latencia real del mando y confirmación visual del
  dueño.

| Dato | Valor |
|---|---|
| Versión | `1.10.0-tv10`, `versionCode 24` |
| Commits | `f53218a` (Claude, tv10) + `66882d9` (arreglo del pacer y docs) |
| Release | `v1.10.0-tv10` — APK TV 6.72 MB + APK phone 23.64 MB |
| Firma | keystore debug (actualización in-place sobre tv9) |
| Probado en | Amlogic T6D (`alameda`), Android 14, `armeabi-v7a` |
| Sin probar | MTK MT5867 (`beomil`) con tv10 |

---

## 2. Qué trae tv10 y veredicto de cada cambio

| Cambio | Fichero | Veredicto | Evidencia |
|---|---|---|---|
| Audio en hilo propio: cola de 16 frames + `ChiakiAudioFeed` (prio −8) | `cpp/audio-decoder.c/.h` | **Funciona** | El hilo takion ya no espera al codec; `Audio queue full` no aparece; cierre limpio en `audio_decoder_fini` |
| Jitter buffer de audio 20 ms (prebuffer) / 60 ms (tope) | `cpp/audio-output.cpp` | **Funciona** | `underflow=0`, `rebuffer=0`, `level_bytes` 4–10 KB |
| `setpriority` registra fallo al aplicarse | `cpp/video-decoder.c`, `cpp/audio-decoder.c` | **Funciona** | No sale ningún `setpriority(...) failed` |
| `requestUnbufferedDispatch` en la `decorView` (API 30+) | `stream/StreamActivity.kt` | **Sin medir** | Hace falta mando + juego; no hay forma de medir input lag con adb solo |
| Pacer Amlogic con `lead 8333` y `drain 60` | `cpp/video-decoder.c` | **Regresión, corregida** | 36–47 fps, `out_burst` 30–90 (ver §5) |

---

## 3. Matriz completa del pacer (la parte importante)

Seis rondas de 2 s por configuración, mismo TV, misma build, cambiando solo
`debug.chiaki.pacer_lead_us` / `debug.chiaki.pacer_drain_frames` y reconectando:

| `lead` (µs) | `drain` | fps | vsyncs perdidos | `out_burst` |
|---|---|---|---|---|
| 8333 | 60 | **36–55** | 25–55 % | 9–93 |
| 12500 | 60 | 58.1–59.9 | 0–3.2 % | 1–7 |
| 12500 | 0 | **30.7–46.6** | 28–95 % | 89–103 |
| 16666 | 60 | 58.1–59.9 | 0–3.2 % | 0–7 |
| **16666** | **0** | **59.94** | **0/126 en las 6** | **1–2** |

Lectura:

1. **El adelanto tiene que ser un vsync entero (16666 µs).** Con 8333 el frame
   llega justo al vsync del compositor; el buffer no se libera a tiempo y el
   codec entra en ráfagas (sube `out_burst`, baja el fps).
2. **Un adelanto no múltiplo del vsync (12500) no es fiable.** Con `drain 60`
   aguanta; con `drain 0` se descoloca y se hunde a 30–46 fps. No usar valores
   "intermedios" pensando que son un compromiso.
3. **`drain 60` recupera el anclaje a costa de tirar un frame** (rondas de 58.1
   y huecos de 50 ms). Con el adelanto correcto no hace falta: `drain 0` es más
   estable.

Valores por defecto en `66882d9`: `16666 / max_ahead 3 / drain 0`. Las tres
propiedades se leen **al crear la sesión**; para cambiarlas hay que desconectar
y volver a conectar:

```
adb shell setprop debug.chiaki.pacer_lead_us 16666
adb shell setprop debug.chiaki.pacer_max_ahead 3
adb shell setprop debug.chiaki.pacer_drain_frames 0
```

Rango validado en código: `lead` 1000–50000 µs, `max_ahead` 1–6. El log al
arrancar imprime la configuración efectiva:

```
Amlogic pacer: lead 16666 us, max ahead 3 vsync, drain after 0 frames
```

---

## 4. Medidas de tv10 (Amlogic T6D)

### 4.1 Entorno

| | Valor |
|---|---|
| Enlace | 802.11n 1x1, 5 GHz, canal 153 (5765 MHz), 135/150 Mbps PHY |
| RSSI | **−66 / −67 dBm** |
| Bitrate | Auto 10 Mbps; medido 6.4 Mbps en menús de la consola |
| `WifiLock` | `WIFI_MODE_FULL_LOW_LATENCY` (`chiaki:stream`) activo |
| Power save | desactivado por la app (`mPowerSaveDisableRequests 2`) |

### 4.2 Vídeo (sesión tras reiniciar el TV, sin apps de fondo)

| Ventana | fps | vsyncs perdidos | `network_frames_lost` | `decode_avg` |
|---|---|---|---|---|
| 6 rondas tras reiniciar el TV | **59.47 / 59.46 / 59.94 ×3 / 58.10** | 0–3.2 % | 0 | 6.2 ms |
| 5 rondas (sesión con 4 frames perdidos) | 58.5 / 59.0 / **52.1** / 59.9 / 59.9 | 0–6.3 % | 4 en una ventana | 7.6–8.0 ms |
| Tras Home → volver | 58.5–59.9 | 0–2.4 % | 0 | 7.5 ms |

En todas: `submitted == outputs == decoded` (300/300), `queue_dropped=0`,
`no_render=0`. `pacer_resets` sube a 1 justo después de una pérdida de red
(reanclaje correcto); `pacer_drains` se queda en 0.

### 4.3 Audio

- `underflow=0`, `rebuffer=0`, `overflow=0`, `oboe_xrun_delta=0` en todas las
  ventanas.
- `level_bytes` 4.3–10 KB (20–60 ms a 48 kHz estéreo), como se diseñó.
- Al arrancar puede salir **una** ventana con `underflow=1 / rebuffer=1`: es el
  prebuffer inicial de 20 ms, no un fallo recurrente.

### 4.4 Ciclo de vida y regresión

| Prueba | Resultado |
|---|---|
| Home → volver | `Re-injected video header` → `Received IDR frame` en **~400 ms** |
| BACK | cierra en **~380–400 ms**; log: `Stop JNI Session` → `Session has quit` → `Audio Decoder sending EOS buffer` → `JNI Session has quit` |
| 3 reconexiones seguidas | StreamActivity en ~1 s; BACK limpio en las 3; sin ANR ni crash |
| Una reconexión | el IDR tardó >7 s justo tras cerrar la sesión anterior; al reintentar, 400 ms. Se atribuye al enfriamiento de la PS4, no al cliente |

El proceso sobrevive a todo (no hay reinicio de app ni ANR nuevo en
`/data/anr`; el único ANR del TV es del 3 de diciembre).

---

## 5. Por qué fallaba el pacer de tv10 (explicación)

En el Amlogic los PTS son sintéticos (`frame_seq * 16666` µs) y el hilo de
salida libera cada frame con `releaseOutputBufferAtTime(next_render_ns)`. Si
`next_render_ns` cae **dentro del mismo periodo de vsync** que "ahora", el
compositor puede quedarse con el buffer anterior; el buffer del codec no se
libera, el productor se bloquea y el decoder entra en ráfagas (justo el patrón
`out_burst` alto + fps bajo). Con 8.3 ms el margen es de medio vsync y eso pasa
constantemente; con 16.666 ms el frame siempre cae en el vsync siguiente.

El `drain` mitiga el caso de quedarse un vsync de más tras una ráfaga, pero
recortar el timestamp hace que el frame siguiente llegue antes de tiempo y se
pierda otro: por eso con `drain 60` aparecían rondas de 58.1. La combinación
estable es la que ya tenía tv9: **adelanto de un vsync y sin drain**.

---

## 6. Red: el problema que queda (no es de la app)

Evidencia recogida durante las medidas:

- `FEC failed, waiting for IDR frame` dos veces al arrancar una sesión y otra a
  los 6 s; cada vez se recupera con un IDR en ~100 ms.
- `network_frames_lost` de 0 a 8 por ventana de 5 s. Coincide con los huecos de
  33–133 ms en SurfaceFlinger y con las rondas de 52–57 fps.
- La PS4 reporta `rtt` de 72–74 ms estable con picos aislados de ~1000 ms
  (`loss=0`). Es la medida de la consola, no del cliente; sirve como síntoma de
  encolado/retransmisión, no como verdad absoluta.
- La app ya mantiene un `WifiLock` de baja latencia y el power save está
  desactivado: **no queda margen por software en ese frente**.
- El ping a la consola da 2.0–2.8 ms, así que la PS4 va por cable; el tramo malo
  es TV ↔ router.

Acciones que dependen del dueño (van antes que cualquier cambio de código):

1. Acercar el router al TV o el TV al router; apuntar a **RSSI ≥ −60 dBm**.
2. Probar otro canal 5 GHz (149/153/157/161) y confirmar 40 MHz.
3. A/B de bitrate: bajar el Auto del Amlogic de 10 a **8 Mbps**. En un enlace
   justo, menos aire suele reducir retransmisiones y ráfagas.
4. Descartar interferencia (microondas, repetidores, vecinos) y airtime
   fairness del AP.

---

## 7. Trampas de medición encontradas (repetir esto ahorra horas)

1. **Instalar un APK deja al TV con dexopt/escaneo en segundo plano** varios
   minutos: el stream baja a 35–55 fps aunque el código sea correcto. **Reiniciar
   el TV tras instalar** antes de medir.
2. **Las apps de fondo vuelven solas** (YouTube TV 160 MB, Play Store 220 MB,
   Katniss 200 MB). Con ellas: 52–56 fps; con `am force-stop` + `am kill-all`:
   59.9. No es fiable una medida sin mirar `MemFree`/`SwapFree`.
3. **El TV vuelve solo al launcher** (`gathin.tvhome`) tras un rato sin input;
   para medidas largas, desactivar el apagado de pantalla
   (`settings put system screen_off_timeout 2147483647`).
4. `dumpsys SurfaceFlinger --latency` devuelve basura (`>1e17`, `<=0`) si se
   consulta justo al crear la superficie: descartar esas filas y ordenar únicos.
5. `screencap` sale **negro** en el Amlogic (overlay HWC): no es un fallo del
   stream y no sirve para validar imagen.
6. El APK release **no es debuggeable**: nada de `run-as`.
7. Las IPs son DHCP; identificar el TV por `ro.product.device`
   (`beomil` = MTK, `alameda` = Amlogic). En el Amlogic, ADB por
   `_adb-tls-connect._tcp`; tras reiniciar puede reaparecer en `:5555`.

---

## 8. Pendiente y backlog priorizado

| # | Tarea | Por qué | Cómo saber que está hecha |
|---|---|---|---|
| 1 | **Juego real 3 min con movimiento** | Es el criterio de éxito del brief; los menús de la consola no estresan igual | ≥ 59.4 fps, 0 vsyncs perdidos, `network_frames_lost=0` en todas las ventanas |
| 2 | **Wi-Fi** (RSSI, canal, bitrate 8 Mbps) | Única fuente de frames perdidos que queda | 3 min sin `FEC failed` ni `network_frames_lost` |
| 3 | **MTK con tv10** | El hilo de audio y el jitter buffer también corren allí; el pacer no aplica | Mismas métricas que tv9 o mejores; sin underflows |
| 4 | Latencia del mando (`requestUnbufferedDispatch`) | Se añadió sin medir; hace falta mando físico | Comparar `MotionEvent` vs envío (log) o cámara de alta velocidad |
| 5 | Confirmación visual del dueño | Las capturas salen negras | El dueño lo ve y lo confirma |
| 6 | Remoto con tv10 | Tailscale + subnet router ya funcionaba con tv9 | `tailscale ping` directo + sesión estable a 12 Mbps |
| 7 | Fuga del hilo de audio | Es nuevo; solo se han hecho ciclos cortos | `queue_depth` y RSS estables en 10+ min |

Ideas descartadas por medida (no repetirlas): `low-latency`,
`priority=realtime`, `operating-rate=120`, SurfaceTexture+GL, `max-width/height`
en el codec Amlogic, `force-stop` de servicios de Google durante el stream.

---

## 9. Cómo reproducir la validación

```powershell
# Compilar (ruta sin espacios para OpenSSL)
cd android
$env:CHIAKI_CXX_DIR = 'C:\chiaki-native-build'
.\gradlew.bat assembleTvRelease assemblePhoneRelease

# Instalar (el puerto del Amlogic cambia; descubrirlo con `adb mdns services`)
adb connect <IP-TV>:5555
adb -s <IP-TV>:5555 install -r app\build\outputs\apk\tv\release\app-tv-release.apk

# Arrancar sesión (la consola ya está registrada)
adb -s <IP-TV>:5555 shell "am force-stop com.metallic.chiaki"
adb -s <IP-TV>:5555 shell "am start -n com.metallic.chiaki/.main.MainActivity"
# esperar 12 s, tocar la consola de la lista y esperar ~20 s
```

Medición de fps: `dumpsys SurfaceFlinger --latency` sobre la capa
`SurfaceView[...](BLAST)`, columna 1, descartar `>1e17`, ordenar únicos,
intervalo ≥ 25 ms = vsync perdido. El script completo está en
`TV_OPTIMIZATION_BRIEF.md` §6.

Logs que importan:

```
ChiakiMetrics video ... submitted_frames= outputs_total= decoded_frames=
  network_frames_lost= queue_dropped= out_burst= out_stall=
  pacer_resets= pacer_drains=
ChiakiMetrics audio ... underflow= overflow= rebuffer= trimmed_bytes= level_bytes=
Amlogic pacer: lead ... us, max ahead ... vsync, drain after ... frames
```

---

## 10. Archivos tocados en la validación

- `android/app/src/main/cpp/video-decoder.c` — valor por defecto del pacer
  (`16666` / `0`) y comentario con la matriz medida.
- `android/TV_OPTIMIZATION_BRIEF.md` — §0 reescrita con los resultados y la
  regresión.
- `android/TV_BUILD.md` — sección «tv10» con la historia y las trampas.
- `android/TV10_ANALYSIS.md` — este documento.
