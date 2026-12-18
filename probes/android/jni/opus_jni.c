/* WBS Bridge BLOCK-01 P4 探针 · libopus JNI 封装（仅探针用，不进正式 App） */
#include <jni.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <opus.h>

JNIEXPORT jstring JNICALL
Java_com_wbsbd_probe_OpusNative_version(JNIEnv *env, jclass clazz) {
    return (*env)->NewStringUTF(env, opus_get_version_string());
}

JNIEXPORT jlong JNICALL
Java_com_wbsbd_probe_OpusNative_encCreate(JNIEnv *env, jclass clazz,
        jint rate, jint ch, jint bitrate, jint frameMs, jint complexity, jint signal) {
    int err = 0;
    OpusEncoder *enc = opus_encoder_create(rate, ch, signal, &err);
    if (err != OPUS_OK || !enc) return 0;
    opus_encoder_ctl(enc, OPUS_SET_BITRATE(bitrate));
    opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(complexity));
    opus_encoder_ctl(enc, OPUS_SET_SIGNAL(signal));
    /* 帧长由每次 encode 的 samples 数决定（10ms/20ms 均合法） */
    (void)frameMs;
    return (jlong)(intptr_t)enc;
}

JNIEXPORT jbyteArray JNICALL
Java_com_wbsbd_probe_OpusNative_encode(JNIEnv *env, jclass clazz, jlong h, jshortArray pcm, jint ch) {
    OpusEncoder *enc = (OpusEncoder *)(intptr_t)h;
    if (!enc) return NULL;
    jsize n = (*env)->GetArrayLength(env, pcm);
    jshort *in = (*env)->GetShortArrayElements(env, pcm, NULL);
    unsigned char out[4000];
    int frame = n / ch;
    int len = opus_encode(enc, in, frame, out, sizeof(out));
    (*env)->ReleaseShortArrayElements(env, pcm, in, JNI_ABORT);
    if (len < 0) return NULL;
    jbyteArray arr = (*env)->NewByteArray(env, len);
    (*env)->SetByteArrayRegion(env, arr, 0, len, (jbyte *)out);
    return arr;
}

JNIEXPORT jlong JNICALL
Java_com_wbsbd_probe_OpusNative_decCreate(JNIEnv *env, jclass clazz, jint rate, jint ch) {
    int err = 0;
    OpusDecoder *dec = opus_decoder_create(rate, ch, &err);
    if (err != OPUS_OK || !dec) return 0;
    return (jlong)(intptr_t)dec;
}

JNIEXPORT jshortArray JNICALL
Java_com_wbsbd_probe_OpusNative_decode(JNIEnv *env, jclass clazz, jlong h, jbyteArray data, jint ch) {
    OpusDecoder *dec = (OpusDecoder *)(intptr_t)h;
    if (!dec) return NULL;
    jsize n = (*env)->GetArrayLength(env, data);
    jbyte *in = (*env)->GetByteArrayElements(env, data, NULL);
    short out[5760 * 2]; /* 最大 120ms @48k 立体声 */
    int samples = opus_decode(dec, (unsigned char *)in, n, out, 5760, 0);
    (*env)->ReleaseByteArrayElements(env, data, in, JNI_ABORT);
    if (samples < 0) return NULL;
    jshortArray arr = (*env)->NewShortArray(env, samples * ch);
    (*env)->SetShortArrayRegion(env, arr, 0, samples * ch, out);
    return arr;
}

JNIEXPORT void JNICALL
Java_com_wbsbd_probe_OpusNative_encDestroy(JNIEnv *env, jclass clazz, jlong h) {
    OpusEncoder *enc = (OpusEncoder *)(intptr_t)h;
    if (enc) opus_encoder_destroy(enc);
}

JNIEXPORT void JNICALL
Java_com_wbsbd_probe_OpusNative_decDestroy(JNIEnv *env, jclass clazz, jlong h) {
    OpusDecoder *dec = (OpusDecoder *)(intptr_t)h;
    if (dec) opus_decoder_destroy(dec);
}
