package io.github.nimiz.clipitto

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.AtomicFile
import android.util.Base64
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.security.GeneralSecurityException
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

fun ByteArray.base64(): String = Base64.encodeToString(this, Base64.NO_WRAP)
fun String.fromBase64(): ByteArray = Base64.decode(this, Base64.NO_WRAP)

/** One copy from the PC. A password has [sealed] instead of [text]. */
class Copy(json: JSONObject) {
    val id: Long = json.getLong("id")
    val time: Long = json.getLong("time")
    val note: String = json.optString("note")
    val group: String = json.optString("group")
    val text: String = json.optString("text")
    val sealed: ByteArray? = json.optString("sealed").takeIf { it.isNotEmpty() }?.fromBase64()
    val isPassword get() = sealed != null

    fun matches(words: List<String>) = words.all { w -> listOf(note, group, text).any { it.contains(w, ignoreCase = true) } }
}

/** The PC's password vault as it is stored there: the key that opens the passwords, wrapped with the master password. */
class Vault(json: JSONObject) {
    val salt = json.getString("salt").fromBase64()
    val blocks = json.getInt("blocks")
    val passes = json.getInt("passes")
    val public: String = json.getString("public")
    val wrapped = json.getString("wrapped").fromBase64()
    val open = json.optBoolean("open") // the PC has no master password
}

class Copies(json: JSONObject) {
    val vault = json.optJSONObject("vault")?.let(::Vault)
    val left = json.optInt("left")
    val all: List<Copy> = (json.getJSONArray("passwords").map(::Copy) + json.getJSONArray("copies").map(::Copy)).sortedByDescending { it.time }

    private fun <T> JSONArray.map(make: (JSONObject) -> T) = List(length()) { make(getJSONObject(it)) }
}

/** What the phone keeps: the pairing, the settings and the copies, encrypted with a key in the Android Keystore. */
class Store(context: Context) {
    private val prefs = context.getSharedPreferences("clipitto", Context.MODE_PRIVATE)
    private val file = AtomicFile(File(context.noBackupFilesDir, "copies"))

    /** Off: the PC is asked each time the app is opened. On: only with Sync now. */
    var onlyByButton: Boolean
        get() = prefs.getBoolean("only_by_button", false)
        set(value) = prefs.edit().putBoolean("only_by_button", value).apply()

    val isPaired get() = prefs.contains("shared")
    val pcName: String get() = prefs.getString("pc", null).orEmpty()
    val port get() = prefs.getInt("port", 0)
    val addresses: List<String> get() = prefs.getString("addresses", null).orEmpty().split(',').filter { it.isNotEmpty() }
    val fingerprint: String get() = prefs.getString("fingerprint", null).orEmpty()
    val lastSync get() = prefs.getLong("last_sync", 0)

    fun sharedKey(): ByteArray = decrypt(storeKey(), prefs.getString("shared", null).orEmpty().fromBase64())

    fun setPairing(pc: String, addresses: List<String>, port: Int, shared: ByteArray) {
        forget()
        prefs.edit().putString("shared", encrypt(storeKey(), shared).base64()).putString("pc", pc)
            .putString("addresses", addresses.joinToString(",")).putInt("port", port).apply()
    }

    fun synced(pc: String, addresses: List<String>, fingerprint: String) {
        prefs.edit().putString("pc", pc).putString("addresses", addresses.joinToString(","))
            .putString("fingerprint", fingerprint).putLong("last_sync", System.currentTimeMillis()).apply()
    }

    /** Everything that came from the PC, and the way to it. The setting stays. */
    fun forget() {
        val setting = onlyByButton
        prefs.edit().clear().putBoolean("only_by_button", setting).apply()
        file.delete()
        keystore().run {
            deleteEntry(STORE_KEY)
            deleteEntry(PasswordKey.NAME)
        }
    }

    /** With a key of its own (the Keystore is slow for megabytes), which the Keystore key wraps. */
    fun saveCopies(data: JSONObject) {
        val key = Link.randomBytes(32)
        val wrapped = encrypt(storeKey(), key)
        val body = encrypt(SecretKeySpec(key, "AES"), data.toString().toByteArray())
        key.fill(0)
        val out = file.startWrite()
        try {
            out.write(wrapped.size)
            out.write(wrapped)
            out.write(body)
            file.finishWrite(out)
        } catch (e: IOException) {
            file.failWrite(out)
            throw e
        }
    }

    /** null: nothing yet, or not readable (then the next sync fetches everything). */
    fun loadCopies(): Copies? = try {
        val bytes = file.readFully()
        val end = 1 + bytes[0]
        val key = decrypt(storeKey(), bytes.copyOfRange(1, end))
        val json = decrypt(SecretKeySpec(key, "AES"), bytes.copyOfRange(end, bytes.size))
        key.fill(0)
        Copies(JSONObject(String(json)))
    } catch (e: IOException) {
        unreadable()
    } catch (e: GeneralSecurityException) {
        unreadable()
    } catch (e: RuntimeException) {
        unreadable() // cut short, or not JSON
    }

    private fun unreadable(): Copies? {
        prefs.edit().remove("fingerprint").apply()
        return null
    }

    /** The vault's key, encrypted with [PasswordKey]; it belongs to the vault with this public key. */
    fun protectedSecret(public: String): ByteArray? =
        prefs.getString("secret", null)?.takeIf { prefs.getString("secret_of", null) == public }?.fromBase64()

    fun setProtectedSecret(public: String, encrypted: ByteArray?) {
        prefs.edit().putString("secret", encrypted?.base64()).putString("secret_of", public).apply()
    }

    @Synchronized // two threads must not each make one
    private fun storeKey(): SecretKey = keystore().getKey(STORE_KEY, null) as SecretKey?
        ?: newKey(KeyGenParameterSpec.Builder(STORE_KEY, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT))

    companion object {
        private const val STORE_KEY = "store"
        const val IV_SIZE = 12
        const val AES = "AES/GCM/NoPadding"

        fun keystore(): KeyStore = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }

        fun newKey(spec: KeyGenParameterSpec.Builder): SecretKey =
            KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore").run {
                init(
                    spec.setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                        .setKeySize(256).build(),
                )
                generateKey()
            }

        /** nonce | ciphertext and tag */
        private fun encrypt(key: SecretKey, plain: ByteArray): ByteArray =
            Cipher.getInstance(AES).run {
                init(Cipher.ENCRYPT_MODE, key)
                iv + doFinal(plain)
            }

        private fun decrypt(key: SecretKey, data: ByteArray): ByteArray =
            Cipher.getInstance(AES).run {
                init(Cipher.DECRYPT_MODE, key, GCMParameterSpec(128, data, 0, IV_SIZE))
                doFinal(data, IV_SIZE, data.size - IV_SIZE)
            }
    }
}
