package io.github.nimiz.clipitto

import org.json.JSONObject
import java.io.DataInputStream
import java.io.EOFException
import java.io.IOException
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketException
import java.nio.ByteBuffer
import java.security.SecureRandom

/** What the QR code says: where the PC is, and the secret that works once. */
class PairingCode(val addresses: List<String>, val port: Int, val secret: ByteArray) {
    companion object {
        private const val ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"
        private const val SECRET_BYTES = 16

        /** `clipitto://pair?a=192.168.1.20,10.0.0.5&p=48211&s=...` */
        fun fromLink(link: String): PairingCode? {
            if (!link.startsWith("clipitto://pair?")) return null
            val query = link.substringAfter('?').split('&').associate { it.substringBefore('=') to it.substringAfter('=', "") }
            return of(query["a"].orEmpty().replace("%2C", ",", ignoreCase = true).split(','), query["p"], query["s"].orEmpty())
        }

        /** Typed: `192.168.1.20:48211`, and the code with or without spaces. A pasted link in either field works too. */
        fun fromTyped(address: String, code: String): PairingCode? =
            fromLink(address.trim()) ?: fromLink(code.trim())
                ?: of(listOf(address.trim().substringBefore(':')), address.trim().substringAfter(':', ""), code)

        private fun of(addresses: List<String>, port: String?, code: String): PairingCode? {
            val usable = addresses.filter { Link.isHomeAddress(it) }
            val number = port?.toIntOrNull()?.takeIf { it in 1..65535 }
            val secret = fromBase32(code)
            return if (usable.isEmpty() || number == null || secret == null) null else PairingCode(usable, number, secret)
        }

        private fun fromBase32(text: String): ByteArray? {
            val out = ByteBuffer.allocate(SECRET_BYTES)
            var bits = 0
            var count = 0
            for (c in text.uppercase()) {
                if (c == ' ' || c == '-') continue
                val value = ALPHABET.indexOf(c)
                if (value < 0) return null
                bits = (bits shl 5) or value
                count += 5
                if (count >= 8) {
                    count -= 8
                    if (!out.hasRemaining()) return null
                    out.put((bits shr count).toByte())
                    bits = bits and ((1 shl count) - 1)
                }
            }
            return if (out.hasRemaining()) null else out.array()
        }
    }
}

/** The PC is there, but it does not know this phone (any more). */
class RefusedException : IOException()

/** One request to the PC and its reply, encrypted (src/phonelink/PhoneLink.h). Not for the main thread. */
object Link {
    private const val CONNECT_MS = 1500
    private const val READ_MS = 15_000
    private const val FIND_MS = 1500
    private const val HELLO_ANSWER_SIZE = 64
    private const val MAX_REPLY = 32 * 1024 * 1024
    private val random = SecureRandom()

    fun randomBytes(size: Int) = ByteArray(size).also(random::nextBytes)

    /** An IPv4 address of a private network, written as numbers: no name is looked up and nothing goes to the internet. */
    fun isHomeAddress(text: String): Boolean = homeAddress(text) != null

    // Made from the numbers that were checked: a system parser may read 010 as 8.
    private fun homeAddress(text: String): InetAddress? {
        val parts = text.split('.').map { it.toIntOrNull() ?: return null }
        if (parts.size != 4 || parts.any { it !in 0..255 }) return null
        val (a, b) = parts
        val home = a == 10 || (a == 172 && b in 16..31) || (a == 192 && b == 168) || (a == 169 && b == 254)
        return if (home) InetAddress.getByAddress(ByteArray(4) { parts[it].toByte() }) else null
    }

    /** Tries the known addresses, then asks the network. Returns the reply and the address that answered. */
    fun ask(addresses: List<String>, port: Int, shared: ByteArray, request: JSONObject): Pair<JSONObject, String> {
        var failure: IOException? = null
        for (address in addresses.filter(::isHomeAddress)) {
            try {
                return exchange(address, port, shared, request) to address
            } catch (e: IOException) {
                // Another device can have the PC's former address: its "no" is not the PC's.
                if (failure !is RefusedException) failure = e
            }
        }
        val found = find(port, shared)
        if (found != null) return exchange(found, port, shared, request) to found
        throw failure ?: IOException("no address")
    }

    private fun exchange(address: String, port: Int, shared: ByteArray, request: JSONObject): JSONObject {
        Socket().use { socket ->
            val target = homeAddress(address) ?: throw IOException("not a home address")
            socket.connect(InetSocketAddress(target, port), CONNECT_MS)
            socket.soTimeout = READ_MS
            val ephemeral = randomBytes(32)
            val input = DataInputStream(socket.getInputStream())
            val answer = ByteArray(HELLO_ANSWER_SIZE)
            try {
                socket.getOutputStream().write(Native.hello(shared, ephemeral))
                input.readFully(answer)
            } catch (e: EOFException) {
                throw RefusedException()
            } catch (e: SocketException) {
                throw RefusedException() // closed without a word
            }
            val channel = Native.finish(answer, shared, ephemeral)
            ephemeral.fill(0)
            if (channel == 0L) throw RefusedException()
            try {
                val sealed = Native.seal(channel, request.toString().toByteArray())
                socket.getOutputStream().write(ByteBuffer.allocate(4 + sealed.size).putInt(sealed.size).put(sealed).array())
                val size = input.readInt()
                if (size !in 16..MAX_REPLY) throw IOException("bad size")
                val reply = ByteArray(size)
                input.readFully(reply)
                val plain = Native.open(channel, reply) ?: throw IOException("damaged reply")
                return JSONObject(String(plain))
            } finally {
                Native.close(channel)
            }
        }
    }

    /** The PC's address has changed: ask on the network. Only this PC can read the question and answer it. */
    private fun find(port: Int, shared: ByteArray): String? = try {
        DatagramSocket().use { socket ->
            socket.broadcast = true
            socket.soTimeout = FIND_MS
            val nonce = randomBytes(16)
            val question = Native.findMessage(shared, nonce)
            socket.send(DatagramPacket(question, question.size, InetAddress.getByName("255.255.255.255"), port))
            val packet = DatagramPacket(ByteArray(64), 64)
            val end = System.nanoTime() + FIND_MS * 1_000_000L
            var found: String? = null
            while (found == null && System.nanoTime() < end) {
                packet.length = 64
                socket.receive(packet)
                val from = packet.address.hostAddress.orEmpty()
                if (isHomeAddress(from) && Native.isHere(packet.data.copyOf(packet.length), shared, nonce)) found = from
            }
            found
        }
    } catch (e: IOException) {
        null // nobody answered, or no network
    }
}
