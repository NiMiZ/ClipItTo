// The Kotlin side is Native.kt. Only conversions here; the protocol is src/phonelink.
#include "PhoneLink.h"

#include <jni.h>

#include <utility>

using namespace clipitto::phonelink;

namespace {

Bytes toBytes(JNIEnv* env, jbyteArray array)
{
    Bytes out(std::size_t(env->GetArrayLength(array)));
    env->GetByteArrayRegion(array, 0, jsize(out.size()), reinterpret_cast<jbyte*>(out.data()));
    return out;
}

// A key from Java, wiped after use. One that is not 32 bytes long becomes one that opens nothing.
struct SecretKey {
    Key key{};

    SecretKey(JNIEnv* env, jbyteArray array)
    {
        if (env->GetArrayLength(array) == jsize(key.size())) {
            env->GetByteArrayRegion(array, 0, jsize(key.size()), reinterpret_cast<jbyte*>(key.data()));
        }
    }
    ~SecretKey() { wipe(key); }
    SecretKey(const SecretKey&) = delete;
    SecretKey& operator=(const SecretKey&) = delete;
};

jbyteArray toJava(JNIEnv* env, View data)
{
    const jbyteArray out = env->NewByteArray(jsize(data.size()));
    if (out) {
        env->SetByteArrayRegion(out, 0, jsize(data.size()), reinterpret_cast<const jbyte*>(data.data()));
    }
    return out;
}

// Hands a secret to Java and wipes this copy.
template <typename Secret>
jbyteArray takeSecret(JNIEnv* env, std::optional<Secret> secret)
{
    if (!secret) {
        return nullptr;
    }
    const jbyteArray out = toJava(env, *secret);
    wipe(*secret);
    return out;
}

} // namespace

#define NATIVE(type, name) extern "C" JNIEXPORT type JNICALL Java_io_github_nimiz_clipitto_Native_##name

NATIVE(jbyteArray, pairingKey)(JNIEnv* env, jobject, jbyteArray secret)
{
    return takeSecret(env, std::optional<Key>(pairingKey(toBytes(env, secret))));
}

NATIVE(jbyteArray, hello)(JNIEnv* env, jobject, jbyteArray shared, jbyteArray ephemeral)
{
    return toJava(env, hello(SecretKey(env, shared).key, SecretKey(env, ephemeral).key));
}

NATIVE(jlong, finish)(JNIEnv* env, jobject, jbyteArray answer, jbyteArray shared, jbyteArray ephemeral)
{
    const auto channel = finish(toBytes(env, answer), SecretKey(env, shared).key, SecretKey(env, ephemeral).key);
    return channel ? reinterpret_cast<jlong>(new Channel(*channel)) : 0;
}

NATIVE(jbyteArray, seal)(JNIEnv* env, jobject, jlong channel, jbyteArray plain)
{
    return toJava(env, reinterpret_cast<Channel*>(channel)->seal(toBytes(env, plain)));
}

NATIVE(jbyteArray, open)(JNIEnv* env, jobject, jlong channel, jbyteArray sealed)
{
    return takeSecret(env, reinterpret_cast<Channel*>(channel)->open(toBytes(env, sealed)));
}

NATIVE(void, close)(JNIEnv*, jobject, jlong channel)
{
    delete reinterpret_cast<Channel*>(channel);
}

NATIVE(jbyteArray, findMessage)(JNIEnv* env, jobject, jbyteArray shared, jbyteArray nonce)
{
    return toJava(env, findMessage(SecretKey(env, shared).key, toBytes(env, nonce)));
}

NATIVE(jboolean, isHere)(JNIEnv* env, jobject, jbyteArray here, jbyteArray shared, jbyteArray nonce)
{
    return isHere(toBytes(env, here), SecretKey(env, shared).key, toBytes(env, nonce)) ? JNI_TRUE : JNI_FALSE;
}

NATIVE(jbyteArray, unwrapVault)(JNIEnv* env, jobject, jbyteArray password, jbyteArray salt, jint blocks, jint passes, jbyteArray wrapped)
{
    Bytes typed = toBytes(env, password);
    auto secret = unwrapVault(typed, toBytes(env, salt), std::uint32_t(blocks), std::uint32_t(passes), toBytes(env, wrapped));
    wipe(typed);
    return takeSecret(env, std::move(secret));
}

NATIVE(jbyteArray, openSealed)(JNIEnv* env, jobject, jbyteArray secret, jbyteArray sealed)
{
    return takeSecret(env, openSealed(SecretKey(env, secret).key, toBytes(env, sealed)));
}
