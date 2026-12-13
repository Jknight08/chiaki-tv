# Brief de optimización TV — estado y siguiente trabajo

> Documento de traspaso. Escrito el **2026-12-12** sobre `1.10.0-tv10`
> (`versionCode 24`). La historia detallada de cada parche está en
> **`TV_BUILD.md`**; aquí va lo que un agente nuevo necesita para continuar sin
> repetir pruebas ya hechas. El análisis completo de la validación de tv10
> (matriz del pacer, red y trampas de medición) está en **`TV10_ANALYSIS.md`**.

---

## 0. Cambios de tv10 (medidos en el Amlogic T6D el 2026-12-12)

`versionCode 24` / `versionName 1.10.0-tv10`. Todo se puede desactivar sin
recompilar con propiedades `debug.chiaki.*` (se leen al crear la sesión).

| Cambio | Fichero | Qué arregla | Cómo volver atrás |
|---|---|---|---|
| Entrega de eventos del mando sin agrupar (`requestUnbufferedDispatch` en la `decorView`, API 30+) | `stream/StreamActivity.kt` | Android agrupaba los `MotionEvent` del mando por frame: hasta ~16 ms de input lag | quitar el bloque (no hay propiedad) |
| Jitter buffer de audio: colchón de 20 ms al arrancar y tras vaciarse, tope de 60 ms tirando lo más antiguo | `cpp/audio-output.cpp` | `underflow=181 overflow=21` por ventana (P5): microcortes de audio y latencia de audio que crecía tras ráfagas | `AUDIO_PREBUFFER_MS` / `AUDIO_MAX_LATENCY_MS` |
| Decoder de audio fuera del hilo de red: cola de 16 frames + `ChiakiAudioFeed` (prioridad −8) | `cpp/audio-decoder.c/.h` | el audio esperaba al codec (hasta 10 ms por frame) en el hilo takion, el mismo que recibe el vídeo y manda los ACK: frenaba la recepción | revertir el commit |
| `setpriority` de los hilos de vídeo/audio registra si falla | `cpp/video-decoder.c`, `cpp/audio-decoder.c` | P4: saber si la prioridad se aplica de verdad | — |
| Pacer Amlogic con `pacer_lead_us` y `pacer_drain_frames` ajustables | `cpp/video-decoder.c` | instrumentación; por defecto queda como tv9 (ver abajo) | `setprop debug.chiaki.pacer_lead_us 16666`, `pacer_drain_frames 0` |

### Resultados medidos (Amlogic, 6 rondas de 2 s)

| Configuración del pacer | fps | vsyncs perdidos | out_burst |
|---|---|---|---|
| `lead 8333` (medio vsync) | **36–55** | 25–55 % | 9–93 |
| `lead 12500` + `drain 60` | 58.1–59.9 | 0–3.2 % | 1–7 |
| `lead 12500` + `drain 0` | **30–46** | 28–95 % | 89–103 |
| `lead 16666` + `drain 60` | 58.1–59.9 | 0–3.2 % | 0–7 |
| **`lead 16666` + `drain 0`** (por defecto) | **59.94** | **0/126 en las 6** | **1–2** |

Conclusión: **el adelanto tiene que ser un vsync entero**. Con menos margen el
frame pierde el vsync del compositor, el buffer no se libera y el codec entra en
ráfagas (justo el síntoma que se veía en tv9 antes del pacer). Los 8.3 ms de
tv10 eran una regresión; se corrigió el valor por defecto y el drain se deja en
0. Un adelanto intermedio (12500) tampoco vale: con `drain 0` se descoloca y
cae a 30–46 fps. El análisis completo está en **`TV10_ANALYSIS.md`**.

El resto de tv10 se comporta bien:

- **Audio**: `underflow=0`, `rebuffer=0`, `overflow=0`, `level_bytes` 4.3–9.2 KB
  (antes `underflow=181`). El jitter buffer y el hilo de audio funcionan. Al
  arrancar puede salir un `underflow=1 / rebuffer=1`: es el prebuffer inicial.
- **Decoder**: 300/300, 5.4–10 ms, `queue_dropped=0`, `network_frames_lost=0`
  salvo los 3–8 frames que pierde el Wi-Fi de vez en cuando (RSSI −66 dBm).
- **setpriority**: no aparece ningún `... setpriority(...) failed`: las
  prioridades se aplican.

Regresión hecha en el T6D:

- **Home → volver**: pide IDR y reanuda en ~400 ms desde que se crea el
  decoder (`Re-injected video header` → `Received IDR frame`).
- **BACK**: cierra en ~380–400 ms; el log va `Stop JNI Session` →
  `Session has quit` → `Audio Decoder sending EOS buffer` →
  `JNI Session has quit`, sin cuelgues.
- **3 reconexiones seguidas**: StreamActivity en ~1 s y BACK limpio en todas.
  Una vez el IDR tardó > 7 s (la consola venía de cerrar la sesión anterior);
  en el siguiente intento llegó en ~400 ms. No es un fallo del cliente.

Pendiente de medir de tv10: `requestUnbufferedDispatch` (hace falta un mando y
un juego real) y la prueba de 3 min con movimiento (§1).

Métricas nuevas: `ChiakiMetrics video ... pacer_resets= pacer_drains=` y
`ChiakiMetrics audio ... rebuffer= trimmed_bytes= level_bytes=`. Las
propiedades `debug.chiaki.*` se leen al crear la sesión: cambiarlas y volver a
conectar.

Qué mirar al medir:
- Amlogic: 6 rondas ≥ 59.4 fps. Si salen rachas de 30–45 fps con `out_burst`
  alto, mirar `Amlogic pacer: lead ...` en el log: alguien bajó el adelanto.
- Audio: `underflow`/`rebuffer` ≈ 0; `level_bytes` entre ~4000 y ~11500
  (20–60 ms a 48 kHz estéreo).
- No debe salir `Audio queue full`; si sale a menudo, el codec de audio no da
  abasto y hay que mirarlo.
- Regresión: conectar/desconectar varias veces y salir con BACK sin que se
  cuelgue (hay un hilo nuevo que se para en `audio_decoder_fini`).

---

## 1. Objetivo y criterio de éxito

Conseguir **60 fps estables, sin pérdida de paquetes y sin microcortes** en dos
TVs Android DAEWOO muy justos de hardware, por **Wi-Fi 5 GHz** (no hay Ethernet),
jugando en local y en remoto.

Se considera conseguido cuando, durante **3 minutos seguidos de un juego real con
movimiento**:

| Métrica | Objetivo |
|---|---|
| fps (SurfaceFlinger, columna 1) | ≥ 59.4 sostenido |
| vsyncs perdidos | 0 (intervalos ≥ 25 ms) |
| `network_frames_lost` / `queue_dropped` | 0 en todas las ventanas de 5 s |
| `decoded_frames` vs `submitted_frames` | 300/300 |
| `decode_latency_avg_us` | < 12 000 |

Prioridad del dueño: **fluidez antes que calidad de imagen**. La PS4 base no da
más de 720p H.264, así que bajar bitrate es una palanca aceptable.

---

## 2. Hardware real (importante: son dos SoC distintos)

| | **MediaTek MT5867** | **Amlogic T6D** |
|---|---|---|
| `ro.product.device` | `beomil` | `alameda` |
| Modelo | DAEWOO AI SMART TV | DAEWOO AI SMART TV |
| Android | 14 (SDK 34) | 14 (SDK 34) |
| ABI | **solo armeabi-v7a** | **solo armeabi-v7a** |
| Panel | 1280x720 @ 60.000004 Hz | 1280x720 @ 60 Hz |
| RAM | 954 MB, `ro.config.low_ram=true` | 993 MB |
| Decoder H.264 | `c2.mtk.avc.decoder` (HW) | decoder HW Amlogic |
| Red | Wi-Fi 5 802.11ac, 780 Mbps, **-32 dBm** | **802.11n 1x1, 72 Mbps máx, -68 dBm** |

El MTK ya está resuelto. **El que da guerra es el Amlogic**, y su límite actual
es el enlace Wi-Fi, no la app.

---

## 3. Perfiles por SoC (no mezclarlos)

| Ajuste | MTK | Amlogic |
|---|---|---|
| PTS de entrada al codec | **reloj monotónico real** | **sintético** `frame_seq * 16666 µs` |
| `frame-rate` / `operating-rate` en el `AMediaFormat` | **60 / 60** | **NO se envían** |
| Salida | `releaseOutputBuffer` | `releaseOutputBufferAtTime` con un vsync por frame |
| Bitrate local | 30 Mbps | 10 Mbps (auto, tope 15) |
| Bitrate remoto (fuera de casa) | 12 Mbps | 12 Mbps |

Motivos, con números, en `TV_BUILD.md`. Resumen: con PTS real el Amlogic retenía
~60 frames (967 ms de latencia); con PTS sintético baja a 7–16 ms. En el MTK al
revés: con PTS sintético tira la mitad de frames. **Son estrategias opuestas a
propósito.**

---

## 4. Estado actual (medido el 2026-12-12, Amlogic)

- TV accesible en `192.168.1.110:41781` (puerto mDNS; ver §5). App `tv9`.
- **Cleaner TV aplicado** por el dueño en el TV.
- En reposo: `MemFree` 71 MB, `MemAvailable` 422 MB, swap en uso **336 MB**
  (antes 635 MB), 375 tareas.
- Con stream: `MemFree` 55 MB, `MemAvailable` 343 MB, swap 383 MB.
- Frame pacing, 6 rondas seguidas:

```
59.94 fps  0/125 perdidos  max 16.8 ms
59.47 fps  1/126 perdidos  max 33.4 ms
59.46 fps  1/125 perdidos  max 33.3 ms
59.94 fps  0/126 perdidos  max 16.7 ms
59.46 fps  1/125 perdidos  max 33.3 ms
59.47 fps  1/126 perdidos  max 33.3 ms
```

- Decoder: `submitted=300 decoded=300`, 6.3–8.6 ms, `queue_dropped=0`,
  `input_fail=0`, `no_render=0`.

### Lo que aún falla: ráfagas de red

Prueba de 90 s (16 ventanas de 5 s): **14 limpias**, 2 con pérdida:

```
ventana 15: sub=275 dec=275  lost=5
ventana 16: sub=282 dec=228  lost=7
```

Log: `measured=7.2%`, `Detected missing or corrupt frame(s)`,
`ChiakiMetrics gap gap_count=1 recovery_latency_avg_us=58984`. Son cortes de
~0.3–0.5 s cada ~40 s. La consola reacciona bajando `target_bitrate` a
~6.87 Mbps.

En reposo el enlace parece sano:

```
ping PS4  (192.168.1.99): 20/20, 0 %, 2.1–12.6 ms (media 4.0)
ping router (192.168.1.1): 20/20, 0 %, 1.7–4.5 ms
```

**Conclusión actual: el cuello de botella es el aire, no el decoder.** Enlace
1x1 de 72 Mbps a -68 dBm con vídeo de ~7 Mbps: cualquier ráfaga de
retransmisión/interferencia tira 5–7 frames.

---

## 5. Backlog priorizado (con hipótesis y cómo validar)

### P0 — Arreglar el enlace Wi-Fi del Amlogic
1. **RSSI**: -68 dBm es mediocre. Acercar TV y AP, o AP y TV. Objetivo ≤ -60.
2. **Ancho de canal**: está en 20 MHz, 5765 MHz. Si el AP permite 40 MHz, el PHY
   pasa de 72 a 150 Mbps. Comprobar con `cmd wifi status`.
3. **Canal limpio**: escanear 5 GHz y moverse si hay vecinos solapados.
4. **PS4 por cable**: quita la mitad del problema.
5. **Descartar ahorro de energía / escaneos**: ya está
   `wifi_scan_always_enabled=0`; comprobar `wifi_power_save` y que no haya apps
   escaneando.

Validación: repetir la prueba de 90 s y exigir **16/16 ventanas sin pérdida**.
No dar por bueno un resultado con 1–2 ventanas malas.

### P1 — Validar con juego real
Todas las medidas buenas son con imagen casi estática. Pedir al dueño un juego
con movimiento y medir 2–3 min seguidos (script en §6). Un menú estático usa
<1 Mbps y esconde el problema.

### P2 — Subir bitrate en Amlogic (solo si P0 va bien)
De 10 a 15 Mbps (el tope ya está en `Preferences.videoProfileFor`). A 720p la
diferencia visual es pequeña; **no hacerlo antes de estabilizar la red**.

### P3 — Pacing fino
En `video-decoder.c`, `next_render_ns`:
- si va retrasado se reinicia a `now + 1 vsync` (puede meter un hitch),
- si se adelanta más de 3 vsyncs se reajusta.
Revisar si tras una ráfaga de red conviene **resetear el pacer** en vez de
arrastrar el desfase. Medir `out_stall` antes/después.

### P4 — Hilos
El `output_thread` ya hace `setpriority(-10)`. Probar lo mismo en `feed_thread`
(cola red→decoder) y en el hilo de audio. Cuidado: el proceso no es root, el
`setpriority` puede fallar en silencio; comprobar el retorno.

### P5 — Audio
En el log aparecen `Audio Output Buffer Overflow!` y
`ChiakiMetrics audio underflow=181 overflow=21` con `oboe_xrun_delta=0`. Un
underflow de audio se percibe como microcorte aunque el vídeo vaya bien. Revisar
tamaño de buffer y el `timeout` de `audio-decoder.c`.

### P6 — Memoria
Con Cleaner TV la presión bajó a la mitad y desaparecieron los drops de
presentación. Si vuelven: reiniciar el TV (limpia swap) y no dejar apps abiertas.
**No** matar servicios en caliente (§7).

### P7 — Investigar `out_stall`
Con el stream estable salen `out_burst=7..17` y `out_stall=11..19` por ventana
de 5 s. `out_burst` = salidas separadas <8 ms (ráfaga), `out_stall` = >25 ms
(hueco). Saber si el hueco lo causa el codec esperando input (feed thread) o la
superficie. Instrumentar el tiempo de espera en `dequeueInputBuffer`.

---

## 6. Playbook de medición (copiar y pegar)

### Conectar
```powershell
adb mdns services                       # buscar _adb-tls-connect._tcp del TV
adb connect 192.168.1.110:41781         # el puerto cambia; NO usar 5555
adb -s 192.168.1.110:41781 shell "getprop ro.product.device; getprop ro.board.platform"
```

### Arrancar el stream
```powershell
$d='192.168.1.110:41781'
adb -s $d shell "am force-stop com.metallic.chiaki"
Start-Sleep -Seconds 5
adb -s $d shell "am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -n com.metallic.chiaki/.main.MainActivity"
Start-Sleep -Seconds 12
adb -s $d shell "input tap 640 240"     # tarjeta de la consola (UI 1280x720)
Start-Sleep -Seconds 20
adb -s $d shell "dumpsys window | grep mCurrentFocus"
```

### Medir fps (script que funciona)
```powershell
$d='192.168.1.110:41781'
$lines = adb -s $d shell "dumpsys SurfaceFlinger --list"
$layer = ($lines | Where-Object { $_ -match 'SurfaceView' -and $_ -match 'chiaki' -and $_ -match 'BLAST' } | Select-Object -First 1)
foreach($r in 1..6){
  $raw = adb -s $d shell "dumpsys SurfaceFlinger --latency '$layer'"
  $times=@(); foreach ($l in $raw){$f=$l -split '\s+'; if($f.Count -ge 3){$t=[int64]$f[1]; if($t -gt 0 -and $t -lt 100000000000000000){$times+=$t}}}
  $times=$times|Sort-Object -Unique
  if($times.Count -lt 3){ "ronda $r : sin datos"; Start-Sleep -Seconds 2; continue }
  $deltas=@(); for($i=1;$i -lt $times.Count;$i++){$deltas+=($times[$i]-$times[$i-1])}
  $dur=($times[-1]-$times[0])/1e9
  $lost=($deltas|Where-Object{$_ -ge 25000000}).Count
  "ronda {0}: fps {1:N2}  perdidos {2}/{3} ({4:N2} %)  max {5:N1} ms" -f $r,(($times.Count-1)/$dur),$lost,$deltas.Count,(100*$lost/$deltas.Count),(($deltas|Measure-Object -Maximum).Maximum/1e6)
  Start-Sleep -Seconds 2
}
```

### Métricas del decoder
```powershell
adb -s $d logcat -d -s Chiaki | Select-String 'ChiakiMetrics video' | Select-Object -Last 6 | ForEach-Object { $_.Line }
adb -s $d logcat -d -s Chiaki | Select-String 'missing|corrupt|packet loss|gap gap_count|Audio' | Select-Object -Last 10 | ForEach-Object { $_.Line }
```

### Significado de los campos
| Campo | Qué mide |
|---|---|
| `submitted_frames` | frames que entraron al codec en la ventana |
| `outputs_total` / `decoded_frames` | frames que salieron / con latencia válida |
| `queue_dropped` | frames tirados por la cola red→decoder (si >0, el decoder no da abasto) |
| `network_frames_lost` | frames que el protocolo dio por perdidos |
| `input_fail` / `no_render` | fallos de `queueInputBuffer` / salidas vacías |
| `decode_latency_avg_us` | enqueue→dequeue; sano 6–9 ms |
| `out_burst` / `out_stall` | salidas <8 ms / huecos >25 ms |

### Regresión que hay que comprobar en cada build
1. Amlogic: 6 rondas ≥ 59.4 fps y `decoded == submitted`.
2. Home → volver: `Re-injected video header` → `requesting IDR` → `Received IDR`,
   imagen en < 300 ms, sin ANR y sin `already in use`.
3. Overlay de ajustes del TV: no debe cortar el stream.
4. MTK: sigue con PTS real, `frame-rate=60`, 30 Mbps y ~59.5 fps.
5. Remoto: con la consola fuera de la subred local, log
   `Remote console ..., bitrate ... -> 12000 kbps` y toast.
6. Registro de consola nuevo sigue funcionando (PIN de 8 dígitos).

---

## 7. Cosas ya probadas que NO hay que repetir

| Prueba | Resultado |
|---|---|
| `low-latency` + `priority=realtime` (MTK) | 59 → 50 fps en Tekken 7 |
| `operating-rate=120` | sin mejora, más drops |
| PTS sintético en MTK | 300 → 162 frames |
| `frame-rate`/`operating-rate` en Amlogic | techo de 40 fps, 1 de cada 3 descartado |
| `releaseOutputBuffer` a secas en Amlogic | ~54 fps (hace falta el pacer) |
| `max-width/height` 720p en Amlogic (`debug.chiaki.maxgeometry`) | el codec lo ignora, `geomBufferSize` sigue 1920x1088 |
| SurfaceTexture + GL | peor que surface directo |
| `force-stop` de servicios Google TV en caliente | vuelven y empeoran los fps |
| `setSustainedPerformanceMode` en TV | quita margen de burst, peor |
| Capturar el stream con `screencap` | negro: overlay HWC (`composition type=DEVICE`) |

---

## 8. Mapa del código

| Fichero | Qué hay |
|---|---|
| `android/app/src/main/cpp/video-decoder.c` | PTS por SoC, cola `FRAME_QUEUE_DEPTH=8` + `feed_thread`, pacer Amlogic, EOS/kill sin deadlock, guardado de SPS/PPS, métricas |
| `android/app/src/main/cpp/video-decoder.h` | struct, cola, `csd[512]`, métricas |
| `android/app/src/main/cpp/chiaki-jni.c` | attach JNI por hilo (`pthread_key`), reinyección de cabecera + petición de IDR al recuperar superficie |
| `android/app/src/main/cpp/audio-decoder.c` | liberación de `codec_mutex` en timeout |
| `lib/src/frameprocessor.c` | logs FEC bajados a `CHIAKI_LOGV` |
| `lib/src/streamconnection.c` | clamp del packet loss reportado |
| `common/Preferences.kt` | `isAmlogic`, `videoProfileFor`, `isHostOnLocalNetwork`, `remoteBitrate=12000` |
| `main/MainActivity.kt` | perfil por host + toast remoto + reenganche |
| `session/ActiveStream.kt` | registro de sesión viva (nuevo) |
| `session/StreamSession.kt` | `isAlive`, register/clear |
| `stream/StreamActivity.kt` | ciclo de vida TV, cierre con BACK |
| `stream/StreamViewModel.kt` | `onCleared()` cierra la sesión |
| `regist/RegistActivity.kt` | PIN 8 dígitos, Account ID base64 8 bytes |
| `touchcontrols/*` | **trabajo aparte del dueño** (editor de controles, botones combo). No relacionado con el rendimiento de TV: no lo rompas, no lo mezcles |

Los flavors están en `android/app/build.gradle`: `tv` (armeabi-v7a) y `phone`
(todas las ABIs). El código es el mismo.

---

## 9. Trampas del entorno

- **`screencap` negro** en Amlogic (overlay HWC). No concluyas que no se ve.
- **APK release no debuggable**: `run-as` no funciona. Para inspeccionar, usa
  logcat y `dumpsys`.
- **IPs DHCP**: el Amlogic llegó a estar en `.107`, ahora en `.110`. Identifica
  por `ro.product.device`.
- **`.105` (MTK) está `unauthorized`** para el PC actual: hay que aceptar la
  huella en el TV o emparejar de nuevo.
- **Sin root**: no hay `tcpdump`, ni `drop_caches`, ni acceso a
  `/proc/net/` interesante más allá de lo estándar.
- El TV **no expone ajustes de imagen por ADB**; la nitidez se toca con el mando
  (modo Juego/PC, NR off).
- `loadavg` alto y procesos en estado `D` son **normales** en este SoC (hilos de
  driver del TV esperando hardware), no es contención de CPU.
- El SoC va a **71–74 °C con throttling desde 65 °C**: es estable y no
  correlaciona con los drops, pero no ayuda.

---

## 10. Entrega y firma

- APK TV: `app/build/outputs/apk/tv/release/app-tv-release.apk` (~7 MB).
- `versionCode 23` / `versionName 1.10.0-tv9`.
- Firmado con **keystore debug** para poder actualizar in-place sin perder las
  consolas registradas. Si se configura `chiakiKeystore` en `local.properties`,
  el APK de TV cambiaría de certificado: mover `signingConfig` al flavor `tv`
  si eso pasa.
- Flavor `phone` sin tocar (`versionCode 12`).

---

## 11. Preferencias del dueño

- Respuesta y documentación **en español**.
- Fluidez > gráficos. Sin Ethernet: todo por Wi-Fi 5G.
- Los parches de rendimiento se hacen **en la TV**; el móvil no se toca.
- El repo **Cleaner TV** se aplica solo cuando él lo pide.
- No embeber Tailscale en la APK.
- Él registra/valida las consolas; no automatizar el flujo de registro con datos
  reales ni commitearlos.
