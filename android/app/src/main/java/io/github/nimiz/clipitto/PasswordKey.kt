package io.github.nimiz.clipitto

import android.app.Activity
import android.hardware.biometrics.BiometricManager.Authenticators.BIOMETRIC_STRONG
import android.hardware.biometrics.BiometricManager.Authenticators.DEVICE_CREDENTIAL
import android.hardware.biometrics.BiometricPrompt
import android.os.CancellationSignal
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import java.security.GeneralSecurityException
import javax.crypto.Cipher
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * The Keystore key around the vault's key. The phone's hardware uses it only after a fingerprint, a face or the screen
 * lock's PIN, each time: the app itself cannot get at a password without it.
 */
class PasswordKey(private val activity: Activity) {
    /** The phone has no screen lock, so there is nothing to ask for. */
    class NoScreenLock : Exception()

    /** Encrypts [secret]; [done] gets null when the user gave up. */
    fun protect(secret: ByteArray, done: (ByteArray?) -> Unit) {
        val key = try {
            Store.newKey(
                KeyGenParameterSpec.Builder(NAME, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                    .setUserAuthenticationRequired(true)
                    .setUserAuthenticationParameters(0, KeyProperties.AUTH_BIOMETRIC_STRONG or KeyProperties.AUTH_DEVICE_CREDENTIAL),
            )
        } catch (e: GeneralSecurityException) {
            throw NoScreenLock()
        } catch (e: IllegalStateException) {
            throw NoScreenLock()
        }
        val cipher = Cipher.getInstance(Store.AES).apply { init(Cipher.ENCRYPT_MODE, key) }
        ask(cipher, R.string.auth_protect) { done(it?.finish(secret)?.let { sealed -> cipher.iv + sealed }) }
    }

    /**
     * Decrypts what [protect] made; [done] is not called when the user gave up. False: the key is gone (the screen lock was
     * turned off), so the master password is needed. [lost]: the same, found out only after the user confirmed.
     */
    fun open(encrypted: ByteArray, lost: () -> Unit, done: (ByteArray) -> Unit): Boolean {
        val cipher = try {
            val key = Store.keystore().getKey(NAME, null) as SecretKey? ?: return false
            Cipher.getInstance(Store.AES).apply { init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, encrypted, 0, Store.IV_SIZE)) }
        } catch (e: GeneralSecurityException) {
            return false // KeyPermanentlyInvalidatedException, usually
        }
        ask(cipher, R.string.auth_open) { confirmed ->
            if (confirmed != null) {
                val secret = confirmed.finish(encrypted.copyOfRange(Store.IV_SIZE, encrypted.size))
                if (secret == null) lost() else done(secret)
            }
        }
        return true
    }

    private fun Cipher.finish(data: ByteArray): ByteArray? = try {
        doFinal(data)
    } catch (e: GeneralSecurityException) {
        null
    }

    private fun ask(cipher: Cipher, title: Int, done: (Cipher?) -> Unit) {
        BiometricPrompt.Builder(activity)
            .setTitle(activity.getString(title))
            .setAllowedAuthenticators(BIOMETRIC_STRONG or DEVICE_CREDENTIAL)
            .build()
            .authenticate(
                BiometricPrompt.CryptoObject(cipher), CancellationSignal(), activity.mainExecutor,
                object : BiometricPrompt.AuthenticationCallback() {
                    override fun onAuthenticationSucceeded(result: BiometricPrompt.AuthenticationResult) = done(result.cryptoObject?.cipher)
                    override fun onAuthenticationError(code: Int, message: CharSequence) = done(null)
                },
            )
    }

    companion object {
        const val NAME = "passwords"
    }
}
