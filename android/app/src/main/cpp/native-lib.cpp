#include "AudioImport.h"

#include <jni.h>

#include <exception>
#include <string>

namespace
{
/**
 * Copies a Java UTF string into owned native storage.
 *
 * GetStringUTFChars returns JNI-managed memory; it must be released before
 * returning so each JNI call does not retain a pinned/copied Java string.
 */
std::string fromJavaString(JNIEnv *environment, jstring value)
{
    if (value == nullptr)
    {
        return {};
    }
    const char *characters = environment->GetStringUTFChars(value, nullptr);
    if (characters == nullptr)
    {
        return {};
    }
    const std::string result(characters);
    environment->ReleaseStringUTFChars(value, characters);
    return result;
}
}

/**
 * JNI entry point for MainActivity.nativePrepare().
 *
 * Converts Java paths to native strings, delegates container parsing and
 * extraction to prepareAudio(), then returns the generated paths as a Java
 * String array. Import errors are surfaced to Kotlin as IllegalArgumentException.
 */
extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_cddaplayer_app_MainActivity_nativePrepare(
    JNIEnv *environment,
    jobject,
    jstring selectedPath,
    jstring importDirectory,
    jstring outputDirectory)
{
    try
    {
        const auto files = prepareAudio(
            fromJavaString(environment, selectedPath),
            fromJavaString(environment, importDirectory),
            fromJavaString(environment, outputDirectory));
        jclass stringClass = environment->FindClass("java/lang/String");
        jobjectArray result = environment->NewObjectArray(
            static_cast<jsize>(files.size()), stringClass, nullptr);
        for (std::size_t index = 0; index < files.size(); ++index)
        {
            jstring value = environment->NewStringUTF(files[index].c_str());
            environment->SetObjectArrayElement(result, static_cast<jsize>(index), value);
            environment->DeleteLocalRef(value);
        }
        return result;
    }
    catch (const std::exception &error)
    {
        jclass exceptionClass = environment->FindClass("java/lang/IllegalArgumentException");
        environment->ThrowNew(exceptionClass, error.what());
        return nullptr;
    }
}
