# Jugar fuera de casa (Tailscale)

Objetivo: usar la TV DAEWOO de casa (o cualquier TV Android) desde otra red
para conectarse a la PS4 `192.168.1.99` con chiaki-ng.

## Lo que hay que entender primero

Chiaki habla **UDP y TCP directos** con la consola:

| Puerto | Uso |
|---|---|
| 987 (UDP broadcast) | descubrimiento de consolas en la LAN |
| 9295 (TCP) | petición de sesión / control |
| 9295-9298 y puertos altos (UDP) | takion: vídeo, audio, mandos |

Todo eso funciona sin tocar la app **si la red los enruta**, y eso es
exactamente lo que hace Tailscale: es una VPN a nivel de sistema
(`VpnService`). La app sigue enviando paquetes a `192.168.1.99` y el sistema
los mete en el túnel. **No hay que integrar Tailscale en la APK.**

Lo único que **no** cruza es el descubrimiento: chiaki busca consolas con
broadcast UDP en la subred local y un broadcast no pasa por una VPN. Por eso
la consola hay que **añadirla a mano por IP** (menú *Add Console*).

## Por qué NO embeber Tailscale en la APK

Se puede (es código abierto, `tailscale-android`), pero:

- El cliente es Go: **+30 MB por ABI**. La APK de TV son 6.7 MB en total.
- Habría que levantar un `VpnService` desde una app de vídeo: conflicto con
  otras VPN, permiso de "always-on VPN", y el sistema puede matarlo.
- En un TV de 1 GB con `MemFree` de 44 MB, un runtime Go más el túnel es
  justo lo que provoca los microcortes que estamos combatiendo.
- Habría que mantener actualizaciones de seguridad de la VPN dentro del fork.
- **Y aun así haría falta un nodo en casa**: la consola no puede correr
  Tailscale. Embeberlo no elimina el router de subred.

Alternativa que sí existe en la lib: *hole punching* por PSN (lo usa el Remote
Play oficial). La lib de chiaki-ng lo implementa (`lib/src/remote/holepunch.c`,
`regist.c`), pero **la app Android no lo cablea**: `ConnectInfo` solo lleva
`ps5/host/registKey/morning/videoProfile`. Activarlo es un trabajo grande,
depende de PSN y de los servidores de Sony, y añade una vía de fallo que no
controlamos. Para este caso, Tailscale es más simple y más fiable.

---

## Opción A — App Tailscale en la TV + subnet router en casa (recomendada)

### 1. En casa: anunciar `192.168.1.0/24`

Hace falta **un dispositivo siempre encendido en la LAN de casa** que haga de
*subnet router*: este PC, una Raspberry Pi, un NAS o el propio router.

En Windows (PowerShell como administrador):

```powershell
tailscale up --advertise-routes=192.168.1.0/24
```

En Linux (Raspberry Pi / NAS):

```bash
echo 'net.ipv4.ip_forward=1' | sudo tee -a /etc/sysctl.d/99-tailscale.conf
echo 'net.ipv6.conf.all.forwarding=1' | sudo tee -a /etc/sysctl.d/99-tailscale.conf
sudo sysctl -p /etc/sysctl.d/99-tailscale.conf
sudo tailscale up --advertise-routes=192.168.1.0/24
```

Después, en el panel de Tailscale (<https://login.tailscale.com/admin/machines>):

1. Máquina del nodo de casa → **Edit route settings** → aprobar
   `192.168.1.0/24`.
2. **Disable key expiry** en ese nodo y en el TV (si caduca la clave, un día
   deja de funcionar sin avisar).
3. En el router de casa, **reserva DHCP** para la PS4 (`192.168.1.99`) y para
   el nodo. Si la PS4 cambia de IP, chiaki apunta a una IP muerta.

### 2. En el TV: instalar Tailscale

- Play Store en Android TV: buscar **Tailscale**. Es la app oficial
  (`com.tailscale.ipn`).
- Si la tienda del TV no la tiene, instalar el APK de
  <https://github.com/tailscale/tailscale-android/releases> con
  `adb install`.
- Abrir la app, **Log in** y autenticar con el código de dispositivo desde
  otro equipo (`tailscale.com/a/...`). Ponerle un nombre claro, p. ej.
  `daewoo-tv`.
- En Android **las rutas de subred se aceptan por defecto**; no hay que
  activar `--accept-routes`.
- Si el TV ofrece *Ajustes → Red → VPN → Always-on VPN*, activarlo para que
  Tailscale arranque solo tras un corte de luz. Si no, abrir la app una vez
  después de encender.

### 3. Comprobar el camino (antes de tocar chiaki)

Desde el portátil (con Tailscale conectado):

```powershell
tailscale status
tailscale ping daewoo-tv
tailscale ping 192.168.1.99
```

- `pong` con `via 192.168.x.x:41641` o `direct` → **bien**.
- `via DERP(...)` de forma permanente → **mal**: el tráfico va por un relay,
  con +30-100 ms y jitter. Causas típicas: CGNAT simétrico, firewall de la
  red remota bloqueando UDP, o `--exit-node` en el TV.
- El TV no tiene CLI de Tailscale; el tipo de conexión se ve en el panel de
  administración (máquina → *Connection type*).

### 4. Configurar chiaki en el TV

1. **Añadir la consola a mano**: menú → *Add Console* → host
   `192.168.1.99` (la lista de descubrimiento estará vacía: el broadcast no
   cruza el túnel).
2. **Registrar** una sola vez. El registro muestra un PIN en la pantalla de la
   PS4, así que conviene hacerlo **en casa**. Si se hace en remoto, hace falta
   que alguien lea el PIN.
3. Conectar. El vídeo, el audio, los mandos y el *wakeup* desde modo reposo
   funcionan igual que en local.

### 5. Bitrate en remoto (automático desde tv9)

La app compara la IP de la consola con las subredes de sus interfaces:

- `192.168.1.99` en la misma subred que el TV (en casa) → perfil normal
  (30 Mbps en MTK, 15 Mbps en Amlogic).
- Cualquier otra cosa (Tailscale `100.x`, otra red, VPN) → **perfil remoto**:
  el bitrate *Auto* se limita a **12 Mbps** y se muestra un aviso
  `Remote console: bitrate limited to 12 Mbps`.

En el log: `adb logcat -s ChiakiPreferences`.

Si has fijado un bitrate **a mano**, se respeta tal cual (la app solo avisa
por log si supera los 12 Mbps). En remoto, ponlo a 10000-12000 como máximo.

---

## Opción B — Router de viaje con Tailscale (la más estable)

Un GL.iNet (GL-MT3000 / GL-AXT1800) o cualquier OpenWrt con Tailscale:

- El TV se conecta por Wi-Fi al router de viaje.
- El router corre Tailscale y acepta las rutas (`--accept-routes`).
- Ventajas: no hay `VpnService` en el TV, sobrevive a reinicios y a la falta
  de memoria, y sirve para todos los dispositivos del sitio remoto.
- Inconveniente: hardware extra (~80-120 €) y configurarlo una vez.

Es la opción que recomiendo si vas a usarlo de forma habitual: en un TV de
1 GB, cada proceso de menos cuenta.

## Opción C — Exit node (sin subnet router)

El PC de casa se anuncia como *exit node* (`tailscale up --advertise-exit-node`,
aprobar en el panel) y el TV lo selecciona como salida. Funciona porque el
exit node hace NAT, pero **manda todo el tráfico del TV a casa** (incluido el
vídeo de otras apps) y añade un salto. Solo tiene sentido si ya lo usas para
otras cosas; para chiaki, la opción A es mejor.

---

## Lo que NO hay que hacer

- **Abrir el 9295 en el router hacia Internet.** El protocolo de chiaki no está
  pensado para exposición pública y Sony no lo soporta fuera de PSN. Es un
  riesgo de seguridad y no funciona bien.
- **Tailscale Funnel / exposición pública** de la PS4: mismo problema.
- Meter Tailscale dentro de la APK (ver arriba).

## Números que importan

| Cosa | Valor |
|---|---|
| Subida necesaria en casa | ~15 Mbps sostenidos para 12 Mbps de vídeo (20 Mbps recomendado) |
| Bajada en el sitio remoto | ≥ 20 Mbps estables |
| RTT para jugar cómodo | < 40 ms (por encima de 60-70 ms se nota en shooters) |
| MTU de Tailscale | 1280 (takion hace *path MTU discovery*, así que se ajusta) |
| RAM de Tailscale en el TV | ~40-60 MB (mirar `MemFree` si hay microcortes) |

## Problemas típicos

| Síntoma | Causa probable | Solución |
|---|---|---|
| La consola no aparece en la lista | broadcast no cruza el túnel | *Add Console* con `192.168.1.99` |
| Conecta pero la imagen se congela | subida de casa insuficiente o buffer lleno | bajar bitrate a 8000-10000 |
| `tailscale ping` siempre por DERP | UDP bloqueado o CGNAT | probar otra red; activar `--exit-node` solo como último recurso |
| Funciona y un día deja de conectar | clave del nodo caducada o IP de la PS4 cambiada | quitar *key expiry*; reserva DHCP |
| Tirones rítmicos cada pocos segundos | PMTU/ICMP filtrado | probar MTU 1280 en el nodo; revisar logs de takion |
| El TV pierde Tailscale tras reiniciar | no hay *always-on VPN* | abrir la app tras encender o usar la opción B |

## Checklist de prueba (remoto)

1. `tailscale ping <tv>` y `tailscale ping 192.168.1.99` salen **direct**.
2. En chiaki, la consola manual responde y el registro ya existe.
3. Conectar y comprobar en el log:
   ```
   adb logcat -s ChiakiPreferences Chiaki
   ```
   - `Remote console 192.168.1.99, bitrate 30000 -> 12000 kbps`
   - `ChiakiMetrics video ... queue_dropped=0 network_frames_lost=0`
   - `decode_latency_avg_us` < 12000
4. Medir fps como en `TV_BUILD.md`
   (`dumpsys SurfaceFlinger --latency`): ≥ 59 fps y < 1 % de vsyncs perdidos.
5. Probar Home → volver (debe reenganchar sin reconectar) y el overlay de
   ajustes del TV (no debe cortar).
