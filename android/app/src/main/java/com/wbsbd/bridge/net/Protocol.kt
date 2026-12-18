package com.wbsbd.bridge.net

import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * CONTRACTS v1 · C2.1 帧头（20 字节，小端）
 *
 *  0  magic   u16 = 0x4257 ("WB")
 *  2  ver     u8  = 1
 *  3  type    u8
 *  4  flags   u8   bit0=关键帧(VIDEO)
 *  5  seq     u16  每 type 独立递增，回绕
 *  7  pts_us  i64  微秒；CTRL 用 0
 * 15  payload_len u32
 * 19  reserved u8 = 0
 */
object Protocol {

    const val MAGIC: Int = 0x4257          // putShort 用 Int 掩码，避免符号位
    const val VERSION: Int = 1
    const val HEADER_SIZE: Int = 20

    object Type {
        const val HELLO: Int = 0x01
        const val CTRL: Int = 0x02
        const val VIDEO: Int = 0x03
        const val AUDIO_MIC: Int = 0x04
        const val AUDIO_SPK: Int = 0x05
        const val PING: Int = 0x06
        const val PONG: Int = 0x07
        const val STATS: Int = 0x08
    }

    const val FLAG_KEYFRAME: Int = 0x01

    // C2.4 心跳与断线
    const val PING_INTERVAL_MS: Long = 2000
    const val PONG_TIMEOUT_MS: Long = 6000
    val RECONNECT_BACKOFF_MS: LongArray = longArrayOf(500, 1000, 2000, 5000)

    // C1 标识
    const val TCP_PORT: Int = 27183
    const val LOCAL_SOCKET_NAME: String = "wbsbd"
    const val NSD_SERVICE_TYPE: String = "_wbsbd._tcp"
    const val NSD_SERVICE_NAME: String = "WBSBridge"

    // C2.3 音频参数（BLOCK-01 实测：复杂度 5 最优）
    const val AUDIO_SAMPLE_RATE = 48000
    const val MIC_FRAME_MS = 10
    const val MIC_BITRATE = 24000
    const val SPK_FRAME_MS = 20
    const val SPK_BITRATE = 64000
    const val SPK_CHANNELS = 2
    const val MIC_CHANNELS = 1
}

/**
 * 一个协议帧。payload 为原始字节（JSON 为 UTF-8，VIDEO 为 H.264 Annex-B）。
 */
class Frame(
    @JvmField val type: Int,
    @JvmField val flags: Int = 0,
    @JvmField val seq: Int = 0,
    @JvmField val ptsUs: Long = 0L,
    @JvmField val payload: ByteArray
) {
    fun serialize(): ByteArray {
        val out = ByteBuffer.allocate(Protocol.HEADER_SIZE + payload.size).order(ByteOrder.LITTLE_ENDIAN)
        out.putShort(Protocol.MAGIC.toShort())
        out.put(Protocol.VERSION.toByte())
        out.put(type.toByte())
        out.put(flags.toByte())
        out.putShort(seq.toShort())
        out.putLong(ptsUs)
        out.putInt(payload.size)
        out.put(0.toByte())
        out.put(payload)
        return out.array()
    }

    companion object {
        /** 从完整字节流解出一帧（含帧头）；不完整/非法返回 null */
        fun parse(header: ByteArray, payload: ByteArray): Frame? {
            if (header.size < Protocol.HEADER_SIZE) return null
            val b = ByteBuffer.wrap(header).order(ByteOrder.LITTLE_ENDIAN)
            val magic = b.short.toInt() and 0xFFFF
            if (magic != Protocol.MAGIC) return null
            val ver = b.get().toInt() and 0xFF
            if (ver != Protocol.VERSION) return null
            val type = b.get().toInt() and 0xFF
            val flags = b.get().toInt() and 0xFF
            val seq = b.short.toInt() and 0xFFFF
            val ptsUs = b.long
            val len = b.int
            b.get() // reserved
            if (len < 0 || len != payload.size) return null
            return Frame(type, flags, seq, ptsUs, payload)
        }
    }
}
