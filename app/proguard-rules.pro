-keep class com.ryanmorph.othello.NativeEngine {
    native <methods>;
}
-keepclassmembers class com.ryanmorph.othello.MainActivity$AndroidNativeBridge {
    @android.webkit.JavascriptInterface <methods>;
}
-dontwarn android.webkit.**
