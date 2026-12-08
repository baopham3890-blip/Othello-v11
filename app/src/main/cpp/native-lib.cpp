#include <jni.h>
#include <string>
#include <cstdlib>
#include "othello_engine.hpp"

extern "C" {

JNIEXPORT void JNICALL
Java_com_ryanmorph_othello_NativeEngine_nativeInit(JNIEnv*, jclass) {
  ryanmorph::initEngineOnce();
  ryanmorph::ensureTTAllocated();
}

JNIEXPORT jstring JNICALL
Java_com_ryanmorph_othello_NativeEngine_nativeAnalyze(
    JNIEnv* env,
    jclass,
    jstring blackHexJ,
    jstring whiteHexJ,
    jint turnInt,
    jint varId,
    jint modeInt,
    jstring histJsonJ
) {
  const char* bStr = env->GetStringUTFChars(blackHexJ, nullptr);
  const char* wStr = env->GetStringUTFChars(whiteHexJ, nullptr);
  const char* hStr = histJsonJ ? env->GetStringUTFChars(histJsonJ, nullptr) : nullptr;
  uint64_t bBB = std::strtoull(bStr ? bStr : "0", nullptr, 16);
  uint64_t wBB = std::strtoull(wStr ? wStr : "0", nullptr, 16);
  std::string histJson = hStr ? std::string(hStr) : "";
  if (bStr) env->ReleaseStringUTFChars(blackHexJ, bStr);
  if (wStr) env->ReleaseStringUTFChars(whiteHexJ, wStr);
  if (hStr) env->ReleaseStringUTFChars(histJsonJ, hStr);

  ryanmorph::SearchResult res = ryanmorph::analyzeNative(bBB, wBB, int(turnInt), int(varId), int(modeInt), 0, 0, 0, histJson);
  std::string json = ryanmorph::resultToJson(res);
  return env->NewStringUTF(json.c_str());
}

JNIEXPORT void JNICALL
Java_com_ryanmorph_othello_NativeEngine_nativeCancel(JNIEnv*, jclass) {
  ryanmorph::g_cancel.store(true, std::memory_order_release);
}

JNIEXPORT void JNICALL
Java_com_ryanmorph_othello_NativeEngine_nativeClearTT(JNIEnv*, jclass) {
  ryanmorph::clearLocklessTT();
}

} // extern "C"
