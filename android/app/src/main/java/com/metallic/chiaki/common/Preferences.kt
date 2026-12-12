// SPDX-License-Identifier: LicenseRef-AGPL-3.0-only-OpenSSL

package com.metallic.chiaki.common

import android.content.Context
import android.content.SharedPreferences
import android.content.res.Configuration
import android.net.ConnectivityManager
import android.os.Build
import android.util.Log
import androidx.annotation.StringRes
import androidx.preference.PreferenceManager
import com.metallic.chiaki.R
import com.metallic.chiaki.lib.Codec
import com.metallic.chiaki.lib.ConnectVideoProfile
import com.metallic.chiaki.lib.VideoFPSPreset
import com.metallic.chiaki.lib.VideoResolutionPreset
import io.reactivex.Observable
import io.reactivex.subjects.BehaviorSubject
import java.net.Inet4Address
import java.net.InetAddress
import kotlin.math.max
import kotlin.math.min

class Preferences(context: Context)
{
	enum class Resolution(val value: String, @StringRes val title: Int, val preset: VideoResolutionPreset)
	{
		RES_360P("360p", R.string.preferences_resolution_title_360p, VideoResolutionPreset.RES_360P),
		RES_540P("540p", R.string.preferences_resolution_title_540p, VideoResolutionPreset.RES_540P),
		RES_720P("720p", R.string.preferences_resolution_title_720p, VideoResolutionPreset.RES_720P),
		RES_1080P("1080p", R.string.preferences_resolution_title_1080p, VideoResolutionPreset.RES_1080P),
	}

	enum class FPS(val value: String, @StringRes val title: Int, val preset: VideoFPSPreset)
	{
		FPS_30("30", R.string.preferences_fps_title_30, VideoFPSPreset.FPS_30),
		FPS_60("60", R.string.preferences_fps_title_60, VideoFPSPreset.FPS_60)
	}

	enum class Codec(val value: String, @StringRes val title: Int, val codec: com.metallic.chiaki.lib.Codec)
	{
		CODEC_H264("h264", R.string.preferences_codec_title_h264, com.metallic.chiaki.lib.Codec.CODEC_H264),
		CODEC_H265("h265", R.string.preferences_codec_title_h265, com.metallic.chiaki.lib.Codec.CODEC_H265)
	}

	companion object
	{
		val resolutionDefault = Resolution.RES_720P
		val resolutionAll = Resolution.values()
		val fpsDefault = FPS.FPS_60
		val fpsAll = FPS.values()
		val codecDefault = Codec.CODEC_H265
		val codecAll = Codec.values()

		private const val TAG = "ChiakiPreferences"

		private val ipv4Literal = Regex("^\\d{1,3}(\\.\\d{1,3}){3}$")
	}

	private val sharedPreferences = PreferenceManager.getDefaultSharedPreferences(context)
	private val sharedPreferenceChangeListener = SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
		when(key)
		{
			resolutionKey -> bitrateAutoSubject.onNext(bitrateAuto)
		}
	}.also { sharedPreferences.registerOnSharedPreferenceChangeListener(it) }

	private val resources = context.resources
	private val appContext = context.applicationContext

	// Android TV / set-top boxes: there is no touchscreen and no meaningful
	// vibration/motion hardware. Defaulting these off avoids paying for a
	// full-screen touch overlay that nobody can use and keeps the GPU free
	// for video composition.
	private val isTelevision =
		context.resources.configuration.uiMode and Configuration.UI_MODE_TYPE_MASK == Configuration.UI_MODE_TYPE_TELEVISION

	val discoveryEnabledKey get() = resources.getString(R.string.preferences_discovery_enabled_key)
	var discoveryEnabled
		get() = sharedPreferences.getBoolean(discoveryEnabledKey, true)
		set(value) { sharedPreferences.edit().putBoolean(discoveryEnabledKey, value).apply() }

	val onScreenControlsEnabledKey get() = resources.getString(R.string.preferences_on_screen_controls_enabled_key)
	var onScreenControlsEnabled
		get() = sharedPreferences.getBoolean(onScreenControlsEnabledKey, !isTelevision)
		set(value) { sharedPreferences.edit().putBoolean(onScreenControlsEnabledKey, value).apply() }

	val touchpadOnlyEnabledKey get() = resources.getString(R.string.preferences_touchpad_only_enabled_key)
	var touchpadOnlyEnabled
		get() = sharedPreferences.getBoolean(touchpadOnlyEnabledKey, false)
		set(value) { sharedPreferences.edit().putBoolean(touchpadOnlyEnabledKey, value).apply() }

	val rumbleEnabledKey get() = resources.getString(R.string.preferences_rumble_enabled_key)
	var rumbleEnabled
		get() = sharedPreferences.getBoolean(rumbleEnabledKey, !isTelevision)
		set(value) { sharedPreferences.edit().putBoolean(rumbleEnabledKey, value).apply() }

	val motionEnabledKey get() = resources.getString(R.string.preferences_motion_enabled_key)
	var motionEnabled
		get() = sharedPreferences.getBoolean(motionEnabledKey, !isTelevision)
		set(value) { sharedPreferences.edit().putBoolean(motionEnabledKey, value).apply() }

	val buttonHapticEnabledKey get() = resources.getString(R.string.preferences_button_haptic_enabled_key)
	var buttonHapticEnabled
		get() = sharedPreferences.getBoolean(buttonHapticEnabledKey, !isTelevision)
		set(value) { sharedPreferences.edit().putBoolean(buttonHapticEnabledKey, value).apply() }

	val logVerboseKey get() = resources.getString(R.string.preferences_log_verbose_key)
	var logVerbose
		get() = sharedPreferences.getBoolean(logVerboseKey, false)
		set(value) { sharedPreferences.edit().putBoolean(logVerboseKey, value).apply() }

	val swapCrossMoonKey get() = resources.getString(R.string.preferences_swap_cross_moon_key)
	var swapCrossMoon
		get() = sharedPreferences.getBoolean(swapCrossMoonKey, false)
		set(value) { sharedPreferences.edit().putBoolean(swapCrossMoonKey, value).apply() }

	val resolutionKey get() = resources.getString(R.string.preferences_resolution_key)
	var resolution
		get() = sharedPreferences.getString(resolutionKey, resolutionDefault.value)?.let { value ->
			Resolution.values().firstOrNull { it.value == value }
		} ?: resolutionDefault
		set(value) { sharedPreferences.edit().putString(resolutionKey, value.value).apply() }

	val fpsKey get() = resources.getString(R.string.preferences_fps_key)
	var fps
		get() = sharedPreferences.getString(fpsKey, fpsDefault.value)?.let { value ->
			FPS.values().firstOrNull { it.value == value }
		}  ?: fpsDefault
		set(value) { sharedPreferences.edit().putString(fpsKey, value.value).apply() }

	fun validateBitrate(bitrate: Int) = max(2000, min(50000, bitrate))
	val bitrateKey get() = resources.getString(R.string.preferences_bitrate_key)
	var bitrate
		get() = sharedPreferences.getInt(bitrateKey, 0).let { if(it == 0) null else validateBitrate(it) }
		set(value) { sharedPreferences.edit().putInt(bitrateKey, if(value != null) validateBitrate(value) else 0).apply() }
	val bitrateAuto get() = videoProfileDefaultBitrate.bitrate
	private val bitrateAutoSubject by lazy { BehaviorSubject.createDefault(bitrateAuto) }
	val bitrateAutoObservable: Observable<Int> get() = bitrateAutoSubject

	val codecKey get() = resources.getString(R.string.preferences_codec_key)
	var codec
		get() = sharedPreferences.getString(codecKey, codecDefaultValue.value)?.let { value ->
			Codec.values().firstOrNull { it.value == value }
		}  ?: codecDefaultValue
		set(value) { sharedPreferences.edit().putString(codecKey, value.value).apply() }

	// H.264 is the safe default on TV: the PS4 only speaks H.264 (asking for
	// HEVC costs an extra negotiation round-trip before the server downgrades),
	// and the MTK H.264 decoder has the lowest decode latency on this SoC.
	private val codecDefaultValue get() = if(isTelevision) Codec.CODEC_H264 else codecDefault

	// TV (MT5867): el preset de 720p usa 10 Mbps, que en un panel de 720p se ve
	// blando en movimiento. La red 5G medida está limpia (0 % pérdida, RTT ~2 ms),
	// así que el "Auto" del TV pide 30 Mbps para ganar nitidez.
	//
	// Amlogic (T6D y similares): el enlace es 802.11n 1x1 (72 Mbps máx, RSSI
	// -64 dBm) y a 30 Mbps el buffer se llena en escenas complejas: la imagen
	// se congela y solo se recupera al volver a un menú simple de la PS4.
	// Ahí se usa 15 Mbps, que es el techo real estable de ese enlace.
	private val isAmlogic get() = Build.HARDWARE.contains("amlogic", true)
		|| Build.BOARD.contains("amlogic", true)
		|| Build.BOARD.contains("t6d", true)

	// Techo del bitrate cuando la consola no está en la red local (ver
	// videoProfileFor). 12 Mbps es lo que aguanta una subida típica de fibra
	// (10-20 Mbps) y sobra para 720p60.
	private val remoteBitrate = 12000

	private val videoProfileDefaultBitrate get() = ConnectVideoProfile.preset(resolution.preset, fps.preset, codec.codec).let {
		if(isAmlogic)
			it.copy(bitrate = min(it.bitrate, 15000))
		else if(isTelevision)
			it.copy(bitrate = max(it.bitrate, 30000))
		else
			it
	}
	val videoProfile get() = videoProfileDefaultBitrate.let {
		val bitrate = bitrate
		if(bitrate == null)
			it
		else
			it.copy(bitrate = bitrate)
	}

	/**
	 * Perfil de vídeo para una consola concreta.
	 *
	 * Si la consola no está en ninguna subred local del dispositivo se asume
	 * acceso remoto (Tailscale / VPN / otra red): el enlace de subida de casa
	 * pasa a ser el techo y 30 Mbps no caben. A 12 Mbps la imagen de 720p60
	 * sigue nítida y hay margen para el resto de la casa.
	 *
	 * Un bitrate fijado a mano se respeta tal cual: el usuario puede saber lo
	 * que hace (por ejemplo, fibra simétrica). En ese caso solo se avisa por log.
	 */
	fun videoProfileFor(host: String): ConnectVideoProfile
	{
		val profile = videoProfile
		if(isHostOnLocalNetwork(host))
			return profile

		if(bitrate != null)
		{
			if(profile.bitrate > remoteBitrate)
				Log.i(TAG, "Remote console $host with manual bitrate ${profile.bitrate} kbps (may exceed home upload)")
			else
				Log.i(TAG, "Remote console $host, manual bitrate ${profile.bitrate} kbps")
			return profile
		}

		val capped = profile.copy(bitrate = min(profile.bitrate, remoteBitrate))
		Log.i(TAG, "Remote console $host, bitrate ${profile.bitrate} -> ${capped.bitrate} kbps")
		return capped
	}

	/**
	 * true si [host] cae dentro de alguna subred IPv4 del dispositivo (Wi-Fi,
	 * Ethernet o cualquier interfaz con direcciones). La interfaz de Tailscale
	 * es 100.x/32, así que la consola de casa (192.168.1.x) nunca coincide: eso
	 * es justo lo que queremos detectar.
	 */
	fun isHostOnLocalNetwork(host: String): Boolean
	{
		// Solo literales IPv4: resolver un nombre aquí (DNS) bloquearía el hilo
		// de UI. Un host con nombre se trata como local y no se toca el perfil.
		if(!ipv4Literal.matches(host))
			return true

		val address = try { InetAddress.getByName(host) } catch(e: Exception) { return false }
		if(address.isLoopbackAddress)
			return true
		// IPv6: se deja el perfil normal, no hay forma fiable de saber si es local.
		if(address !is Inet4Address)
			return true

		val cm = appContext.getSystemService(Context.CONNECTIVITY_SERVICE) as? ConnectivityManager
			?: return true

		for(network in cm.allNetworks)
		{
			val linkProperties = cm.getLinkProperties(network) ?: continue
			for(linkAddress in linkProperties.linkAddresses)
			{
				val local = linkAddress.address
				if(local !is Inet4Address)
					continue
				if(sameSubnet(local.address, address.address, linkAddress.prefixLength))
					return true
			}
		}
		return false
	}

	private fun sameSubnet(a: ByteArray, b: ByteArray, prefixLength: Int): Boolean
	{
		if(a.size != 4 || b.size != 4)
			return false
		var remaining = prefixLength.coerceIn(0, 32)
		for(i in 0..3)
		{
			val mask = when
			{
				remaining >= 8 -> 0xFF
				remaining <= 0 -> 0
				else -> (0xFF shl (8 - remaining)) and 0xFF
			}
			if((a[i].toInt() and mask) != (b[i].toInt() and mask))
				return false
			remaining -= 8
		}
		return true
	}
}