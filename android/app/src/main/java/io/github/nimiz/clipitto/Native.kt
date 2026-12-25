package io.github.nimiz.clipitto

/** src/phonelink through cpp/jni.cpp: the same code as on the PC. A null result means wrong key, wrong password or damaged data. */
object Native {
    init {
        System.loadLibrary("clipitto_link")
    }

    external fun pairingKey(secret: ByteArray): ByteArray
    external fun hello(shared: ByteArray, ephemeral: ByteArray): ByteArray
    external fun finish(answer: ByteArray, shared: ByteArray, ephemeral: ByteArray): Long
    external fun seal(channel: Long, plain: ByteArray): ByteArray
    external fun open(channel: Long, sealed: ByteArray): ByteArray?
    external fun close(channel: Long)
    external fun findMessage(shared: ByteArray, nonce: ByteArray): ByteArray
    external fun isHere(here: ByteArray, shared: ByteArray, nonce: ByteArray): Boolean
    external fun unwrapVault(password: ByteArray, salt: ByteArray, blocks: Int, passes: Int, wrapped: ByteArray): ByteArray?
    external fun openSealed(secret: ByteArray, sealed: ByteArray): ByteArray?
}
