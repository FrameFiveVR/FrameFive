# Créditos do app do Quest

O código em `src/` é nosso, escrito do zero (sem código de WiVRn, Ghost VR, VIVR, PS5VR, ALVR ou outro projeto GPL).
Os shaders foram portados da nossa própria página (`fantasma/quest/index.html`). A ideia do realce adaptativo vem do
CAS da AMD (licença MIT); a conta foi escrita aqui.

Peças de terceiros usadas na montagem:

| Peça | De onde | Licença | Como entra |
|---|---|---|---|
| `android_native_app_glue` | Android NDK (`sources/android/native_app_glue`) | Apache-2.0 (Copyright The Android Open Source Project) | compilada direto da pasta do NDK, sem cópia no projeto |
| Carregador do OpenXR (`libopenxr_loader.so`, arm64-v8a) | Khronos `org.khronos.openxr:openxr_loader_for_android` 1.1.65, Maven Central | Apache-2.0 (Copyright The Khronos Group Inc.) | baixado pelo `construir.sh` (sha1 conferido), vai dentro do APK |
| Cabeçalhos do OpenXR (`terceiros/openxr/include/openxr/*.h`) | o mesmo AAR | Apache-2.0 OR MIT (Copyright The Khronos Group Inc.) | só para compilar; texto da licença em `terceiros/openxr/LICENSE` |

Nenhum arquivo da Sony ou de jogo faz parte do app.
