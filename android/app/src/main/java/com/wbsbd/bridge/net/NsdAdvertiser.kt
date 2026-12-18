package com.wbsbd.bridge.net

import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.util.Log

/**
 * NSD/mDNS 注册（CONTRACTS C1: _wbsbd._tcp），供 Host 侧 WiFi 发现。
 * 手机是服务端，只注册不发现。
 */
class NsdAdvertiser(private val ctx: Context) {
    private companion object { const val TAG = "NsdAdvertiser" }

    private var nsd: NsdManager? = null
    private var listener: NsdManager.RegistrationListener? = null
    @Volatile private var registered = false

    val isRegistered: Boolean get() = registered

    fun register() {
        if (registered) return
        val info = NsdServiceInfo().apply {
            serviceName = Protocol.NSD_SERVICE_NAME
            serviceType = Protocol.NSD_SERVICE_TYPE
            port = Protocol.TCP_PORT
        }
        listener = object : NsdManager.RegistrationListener {
            override fun onServiceRegistered(i: NsdServiceInfo) {
                registered = true
                Log.i(TAG, "registered as ${i.serviceName}")
            }
            override fun onRegistrationFailed(i: NsdServiceInfo, code: Int) {
                registered = false
                Log.w(TAG, "registration failed: $code")
            }
            override fun onServiceUnregistered(i: NsdServiceInfo) {
                registered = false
                Log.i(TAG, "unregistered")
            }
            override fun onUnregistrationFailed(i: NsdServiceInfo, code: Int) {
                Log.w(TAG, "unregistration failed: $code")
            }
        }
        try {
            nsd = ctx.getSystemService(Context.NSD_SERVICE) as NsdManager
            nsd?.registerService(info, NsdManager.PROTOCOL_DNS_SD, listener)
        } catch (e: Exception) {
            Log.w(TAG, "register error: ${e.message}")
        }
    }

    fun unregister() {
        val l = listener ?: return
        try { nsd?.unregisterService(l) } catch (e: Exception) {
            Log.w(TAG, "unregister error: ${e.message}")
        }
        listener = null
        registered = false
    }
}
