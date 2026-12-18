#!/usr/bin/env node
/**
 * 模拟 PC Host 监听端（验证「手机主动连电脑」方向）
 *
 * 手机的 WiFi 客户端会 dial 到本脚本；本脚本按契约回 welcome/set_video/set_switch，
 * 并应答 PING。用于在没有真实 PC 时验证 C2 协议在「手机 → 电脑」方向同样成立。
 *
 * 用法：node mock_host.mjs [port] [seconds]
 */
import net from 'node:net';

const PORT = Number(process.argv[2] || 27200);
const SECONDS = Number(process.argv[3] || 30);
const MAGIC = 0x4257, HDR = 20;
const T = { HELLO: 1, CTRL: 2, VIDEO: 3, AMIC: 4, ASPK: 5, PING: 6, PONG: 7, STATS: 8 };
const NAME = { 1: 'HELLO', 2: 'CTRL', 3: 'VIDEO', 4: 'AUDIO_MIC', 5: 'AUDIO_SPK', 6: 'PING', 7: 'PONG', 8: 'STATS' };

const pack = (t, p) => {
  const b = Buffer.isBuffer(p) ? p : Buffer.from(String(p), 'utf8');
  const o = Buffer.alloc(HDR + b.length);
  o.writeUInt16LE(MAGIC, 0); o.writeUInt8(1, 2); o.writeUInt8(t, 3);
  o.writeBigInt64LE(0n, 7); o.writeUInt32LE(b.length, 15);
  b.copy(o, HDR);
  return o;
};

let total = 0;
const server = net.createServer(sock => {
  console.log(`[mock] 手机已连入 ${sock.remoteAddress}:${sock.remotePort}`);
  let buf = Buffer.alloc(0);
  const hist = {};
  sock.on('data', d => {
    buf = Buffer.concat([buf, d]);
    for (;;) {
      if (buf.length < HDR) return;
      const t = buf.readUInt8(3);
      const len = buf.readUInt32LE(15);
      if (buf.length < HDR + len) return;
      const pl = Buffer.from(buf.subarray(HDR, HDR + len));
      buf = buf.subarray(HDR + len);
      hist[t] = (hist[t] || 0) + 1; total++;

      if (t === T.PING) {
        const e = Buffer.alloc(pl.length + 8);
        pl.copy(e);
        e.writeBigInt64LE(BigInt(Date.now()) * 1000n, pl.length);
        sock.write(pack(T.PONG, e));
      } else if (t === T.HELLO) {
        console.log('[mock] HELLO <-', pl.toString().slice(0, 300));
        sock.write(pack(T.CTRL, JSON.stringify({ t: 'welcome', ver: 1, host: 'MockHost/0.1', os: 'win11' })));
        sock.write(pack(T.CTRL, JSON.stringify({ t: 'set_video', w: 1280, h: 720, fps: 30, bitrate_kbps: 3000 })));
        sock.write(pack(T.CTRL, JSON.stringify({ t: 'set_switch', cam: true, mic: true, spk: true })));
      } else if (t === T.STATS && total % 20 === 0) {
        console.log('[mock] STATS', pl.toString());
      } else if (t === T.CTRL) {
        console.log('[mock] CTRL', pl.toString().slice(0, 200));
      }
    }
  });
  sock.on('close', () => {
    console.log('[mock] 连接关闭，帧统计:', JSON.stringify(hist));
    const names = {};
    for (const k of Object.keys(hist)) names[NAME[k] || k] = hist[k];
    console.log('[mock] 按类型:', JSON.stringify(names));
  });
  sock.on('error', e => console.log('[mock] sock error', e.message));
});

server.listen(PORT, '127.0.0.1', () => {
  console.log(`[mock] 监听 127.0.0.1:${PORT}，等待手机连入…（${SECONDS}s）`);
});

setTimeout(() => {
  console.log('[mock] 结束');
  server.close();
  process.exit(0);
}, SECONDS * 1000);
