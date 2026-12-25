package io.github.nimiz.clipitto

import android.app.Activity
import android.app.AlertDialog
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.PersistableBundle
import android.os.SystemClock
import android.text.format.DateUtils
import android.view.Menu
import android.view.MenuItem
import android.view.View
import android.view.ViewGroup
import android.view.WindowInsets
import android.view.WindowManager.LayoutParams.FLAG_SECURE
import android.widget.BaseAdapter
import android.widget.EditText
import android.widget.ListView
import android.widget.RadioGroup
import android.widget.SearchView
import android.widget.TextView
import android.widget.Toast
import org.json.JSONException
import org.json.JSONObject
import java.io.IOException
import java.security.GeneralSecurityException
import java.text.Normalizer
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

/** The copies from the PC: a list to search, with passwords that open only after a fingerprint, a face or the PIN. */
class MainActivity : Activity() {
    private val main = Handler(Looper.getMainLooper())
    private lateinit var store: Store
    private lateinit var status: TextView
    private lateinit var empty: TextView
    private val adapter = CopyAdapter()

    private var copies: Copies? = null
    private var query = ""
    private var onlyPasswords = false
    private var syncing = false
    private var problem: String? = null
    private var lastAsked = -ASK_AGAIN_MS
    private var shownPassword: AlertDialog? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // The copies do not show in the list of recent apps.
        if (Build.VERSION.SDK_INT >= 33) setRecentsScreenshotEnabled(false) else window.addFlags(FLAG_SECURE)
        setContentView(R.layout.activity_main)
        store = Store(this)
        status = findViewById(R.id.status)
        empty = findViewById(R.id.empty)
        findViewById<View>(R.id.root).setOnApplyWindowInsetsListener { view, insets ->
            val bars = insets.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout() or WindowInsets.Type.ime())
            view.setPadding(bars.left, bars.top, bars.right, bars.bottom)
            WindowInsets.CONSUMED
        }
        setActionBar(findViewById(R.id.toolbar))
        findViewById<ListView>(R.id.list).apply {
            adapter = this@MainActivity.adapter
            emptyView = empty
            setOnItemClickListener { _, _, position, _ -> open(this@MainActivity.adapter.getItem(position)) }
        }
        findViewById<RadioGroup>(R.id.filter).setOnCheckedChangeListener { _, id ->
            onlyPasswords = id == R.id.filter_passwords
            refresh()
        }
        findViewById<SearchView>(R.id.search).setOnQueryTextListener(object : SearchView.OnQueryTextListener {
            override fun onQueryTextSubmit(text: String) = false
            override fun onQueryTextChange(text: String): Boolean {
                query = text
                refresh()
                return true
            }
        })
        refresh()
        worker.execute {
            val loaded = store.loadCopies()
            main.post {
                if (copies == null) copies = loaded // a sync can have been faster
                refresh()
            }
        }
    }

    override fun onStart() {
        super.onStart()
        // The PIN screen of a password ends in here too: not a reason to ask the PC again.
        if (!store.onlyByButton && SystemClock.elapsedRealtime() - lastAsked > ASK_AGAIN_MS) sync()
    }

    override fun onStop() {
        super.onStop()
        shownPassword?.dismiss()
    }

    // --- Menu

    override fun onCreateOptionsMenu(menu: Menu): Boolean {
        menuInflater.inflate(R.menu.main, menu)
        return true
    }

    override fun onPrepareOptionsMenu(menu: Menu): Boolean {
        menu.findItem(R.id.sync_now).isEnabled = store.isPaired && !syncing
        menu.findItem(R.id.only_by_button).isChecked = store.onlyByButton
        menu.findItem(R.id.forget).isEnabled = store.isPaired
        return true
    }

    override fun onOptionsItemSelected(item: MenuItem): Boolean {
        when (item.itemId) {
            R.id.sync_now -> sync()
            R.id.only_by_button -> store.onlyByButton = !store.onlyByButton
            R.id.pair -> askForCode()
            R.id.forget -> confirm(R.string.forget_question, R.string.forget) {
                worker.execute { // after a sync that is running: it would bring them back
                    store.forget()
                    main.post {
                        copies = null
                        problem = null
                        refresh()
                    }
                }
            }
            else -> return super.onOptionsItemSelected(item)
        }
        return true
    }

    // --- Pairing

    override fun onActivityResult(request: Int, result: Int, data: Intent?) {
        data?.getStringExtra(ScanActivity.CODE)?.let(PairingCode::fromLink)?.let(::confirmPairing)
    }

    private fun askForCode() {
        val view = layoutInflater.inflate(R.layout.dialog_pair, null)
        val dialog = AlertDialog.Builder(this).setTitle(R.string.pair).setView(view)
            .setPositiveButton(R.string.pair_button) { _, _ ->
                val code = PairingCode.fromTyped(view.textOf(R.id.address), view.textOf(R.id.code))
                if (code == null) toast(R.string.bad_code) else confirmPairing(code)
            }
            .setNegativeButton(android.R.string.cancel, null).show()
        view.findViewById<View>(R.id.scan).setOnClickListener {
            dialog.dismiss()
            startActivityForResult(Intent(this, ScanActivity::class.java), 0)
        }
    }

    // Asked only when there is something to replace.
    private fun confirmPairing(code: PairingCode) {
        if (!store.isPaired) {
            pair(code)
            return
        }
        AlertDialog.Builder(this).setTitle(R.string.pair)
            .setMessage(getString(R.string.pair_replace, code.addresses.joinToString()))
            .setPositiveButton(R.string.pair_button) { _, _ -> pair(code) }
            .setNegativeButton(android.R.string.cancel, null).show()
    }

    private fun pair(code: PairingCode) = inBackground(R.string.pairing) {
        val shared = Native.pairingKey(code.secret)
        val request = JSONObject().put("op", "pair").put("name", "${Build.MANUFACTURER} ${Build.MODEL}")
        val (reply, address) = Link.ask(code.addresses, code.port, shared, request)
        failIfRefused(reply)
        val key = reply.getString("key").fromBase64()
        store.setPairing(reply.getString("pc"), listOf(address) + (code.addresses - address), code.port, key)
        main.post { copies = null } // the replaced PC's copies: gone from the screen too, even if the fetch fails
        fetch()
    }

    // --- Sync

    private fun sync() {
        if (store.isPaired && !syncing) inBackground(R.string.syncing) { fetch() }
    }

    /** On the worker: everything from the PC, when it changed. */
    private fun fetch(): Copies? {
        val request = JSONObject().put("op", "sync").put("have", store.fingerprint)
        val (reply, address) = Link.ask(store.addresses, store.port, store.sharedKey(), request)
        failIfRefused(reply)
        val data = reply.optJSONObject("data")
        val fetched = data?.let(::Copies)
        if (data != null) store.saveCopies(data)
        val others = reply.getJSONArray("addresses").let { list -> List(list.length()) { list.getString(it) } }
        store.synced(reply.getString("pc"), listOf(address) + (others - address), reply.getString("fingerprint"))
        return fetched
    }

    private class PcSaysNo(val text: Int) : IOException()

    private fun failIfRefused(reply: JSONObject) = when (reply.optString("error")) {
        "" -> Unit
        "busy" -> throw PcSaysNo(R.string.pc_busy)
        "keyring" -> throw PcSaysNo(R.string.pc_keyring)
        else -> throw PcSaysNo(R.string.pc_failed)
    }

    private fun inBackground(doing: Int, work: () -> Copies?) {
        syncing = true
        lastAsked = SystemClock.elapsedRealtime()
        problem = getString(doing)
        refresh()
        worker.execute {
            var fetched: Copies? = null
            val failure = try {
                fetched = work()
                null
            } catch (e: PcSaysNo) {
                getString(e.text)
            } catch (e: RefusedException) {
                getString(R.string.refused)
            } catch (e: IOException) {
                getString(R.string.not_found)
            } catch (e: JSONException) {
                getString(R.string.pc_failed)
            } catch (e: GeneralSecurityException) {
                getString(R.string.key_lost)
            } catch (e: RuntimeException) {
                getString(R.string.pc_failed) // a reply that is not as it should be, or the Keystore's own trouble
            }
            main.post {
                syncing = false
                lastAsked = SystemClock.elapsedRealtime()
                fetched?.let { copies = it }
                problem = failure
                refresh()
            }
        }
    }

    // --- The list

    private fun refresh() {
        val words = query.split(' ').filter { it.isNotEmpty() }
        val all = copies?.all.orEmpty()
        adapter.items = all.filter { (it.isPassword || !onlyPasswords) && it.matches(words) }
        val synced = if (store.lastSync == 0L) null else {
            getString(R.string.synced, store.pcName, DateUtils.getRelativeTimeSpanString(store.lastSync, System.currentTimeMillis(), DateUtils.MINUTE_IN_MILLIS))
        }
        val left = copies?.left?.takeIf { it > 0 }?.let { resources.getQuantityString(R.plurals.left, it, it) }
        status.text = listOfNotNull(problem, synced, left).joinToString("\n")
        status.visibility = if (status.text.isEmpty()) View.GONE else View.VISIBLE
        empty.setText(if (!store.isPaired) R.string.not_paired else if (all.isEmpty()) R.string.nothing else R.string.no_match)
        invalidateOptionsMenu()
    }

    private inner class CopyAdapter : BaseAdapter() {
        var items: List<Copy> = emptyList()
            set(value) {
                field = value
                notifyDataSetChanged()
            }

        override fun getCount() = items.size
        override fun getItem(position: Int) = items[position]
        override fun getItemId(position: Int) = items[position].id
        override fun hasStableIds() = true
        override fun getView(position: Int, old: View?, parent: ViewGroup): View {
            val view = old ?: layoutInflater.inflate(R.layout.item_copy, parent, false)
            val copy = items[position]
            view.findViewById<TextView>(R.id.title).apply {
                text = titleOf(copy)
                setCompoundDrawablesRelativeWithIntrinsicBounds(if (copy.isPassword) R.drawable.ic_lock else 0, 0, 0, 0)
            }
            view.findViewById<TextView>(R.id.details).text = listOf(
                copy.group.replace("/", " › "),
                DateUtils.getRelativeTimeSpanString(copy.time).toString(),
            ).filter { it.isNotEmpty() }.joinToString(" · ")
            return view
        }
    }

    private fun titleOf(copy: Copy) = copy.note.ifEmpty { if (copy.isPassword) getString(R.string.password) else copy.text.trim().take(300) }

    // --- One copy

    private fun open(copy: Copy) {
        if (copy.isPassword) {
            openPassword(copy)
            return
        }
        AlertDialog.Builder(this).setTitle(copy.note.ifEmpty { null }).setMessage(copy.text)
            .setPositiveButton(R.string.copy) { _, _ -> toClipboard(copy.text, sensitive = false) }
            .setNegativeButton(R.string.close, null).show()
            .findViewById<TextView>(android.R.id.message)?.setTextIsSelectable(true)
    }

    private fun openPassword(copy: Copy) {
        val vault = copies?.vault ?: return
        val key = PasswordKey(this)
        val protected = store.protectedSecret(vault.public)
        if (protected != null) {
            val lost = { store.setProtectedSecret(vault.public, null) }
            if (key.open(protected, lost) { showPassword(copy, it) }) return
        }
        // The first time, and after a change of the master password or of the phone's lock.
        val withPassword = { typed: ByteArray ->
            worker.execute {
                val secret = Native.unwrapVault(typed, vault.salt, vault.blocks, vault.passes, vault.wrapped)
                typed.fill(0)
                main.post { if (secret == null) toast(R.string.wrong_password) else protect(key, vault, secret, copy) }
            }
        }
        if (vault.open) withPassword(NO_MASTER_PASSWORD.toByteArray()) else askMasterPassword(withPassword)
    }

    private fun protect(key: PasswordKey, vault: Vault, secret: ByteArray, copy: Copy) {
        if (isFinishing || isDestroyed) { // turned meanwhile
            secret.fill(0)
            return
        }
        store.setProtectedSecret(vault.public, null) // its key is replaced now, even if the user gives up
        try {
            key.protect(secret) { encrypted ->
                if (encrypted == null) {
                    secret.fill(0)
                } else {
                    store.setProtectedSecret(vault.public, encrypted)
                    showPassword(copy, secret)
                }
            }
        } catch (e: PasswordKey.NoScreenLock) {
            secret.fill(0)
            AlertDialog.Builder(this).setMessage(R.string.no_screen_lock).setPositiveButton(android.R.string.ok, null).show()
        }
    }

    private fun askMasterPassword(done: (ByteArray) -> Unit) {
        val view = layoutInflater.inflate(R.layout.dialog_master, null)
        val field = view.findViewById<EditText>(R.id.master)
        AlertDialog.Builder(this).setTitle(R.string.master_title).setView(view)
            .setPositiveButton(R.string.unlock) { _, _ ->
                // As PasswordVault::passwordBytes() on the PC.
                val typed = Normalizer.normalize(field.text, Normalizer.Form.NFC).toByteArray()
                field.text.clear()
                toast(R.string.opening)
                done(typed)
            }
            .setNegativeButton(android.R.string.cancel, null).create().showSecure()
    }

    /** Opens the copy with [secret], which is wiped at once: the next password asks again. */
    private fun showPassword(copy: Copy, secret: ByteArray) {
        val plain = copy.sealed?.let { Native.openSealed(secret, it) }
        secret.fill(0)
        if (plain == null) {
            toast(R.string.damaged)
            return
        }
        val text = String(plain)
        plain.fill(0)
        if (isFinishing || isDestroyed) return
        val view = layoutInflater.inflate(R.layout.dialog_password, null)
        view.findViewById<TextView>(R.id.password).text = text
        val dialog = AlertDialog.Builder(this).setTitle(titleOf(copy)).setView(view)
            .setPositiveButton(R.string.copy) { _, _ -> toClipboard(text, sensitive = true) }
            .setNegativeButton(R.string.close, null).create()
        val hide = Runnable { dialog.dismiss() }
        dialog.setOnDismissListener {
            main.removeCallbacks(hide)
            shownPassword = null
        }
        main.postDelayed(hide, SHOW_MS)
        shownPassword = dialog
        dialog.showSecure()
    }

    private fun toClipboard(text: String, sensitive: Boolean) {
        val clipboard = getSystemService(ClipboardManager::class.java)
        val clip = ClipData.newPlainText(getString(R.string.app_name), text)
        if (sensitive) {
            // Android 13 and later do not show such a clip on the screen (ClipDescription.EXTRA_IS_SENSITIVE).
            clip.description.extras = PersistableBundle().apply { putBoolean("android.content.extra.IS_SENSITIVE", true) }
        }
        clipboard.setPrimaryClip(clip)
        if (sensitive) ClearClipboard.schedule(this) else ClearClipboard.cancel(this)
        toast(if (sensitive) R.string.copied_password else R.string.copied)
    }

    // --- Small helpers

    private fun AlertDialog.showSecure() {
        window?.addFlags(FLAG_SECURE) // no screenshot, no screen recording
        show()
    }

    private fun confirm(question: Int, yes: Int, action: () -> Unit) {
        AlertDialog.Builder(this).setMessage(question).setPositiveButton(yes) { _, _ -> action() }
            .setNegativeButton(android.R.string.cancel, null).show()
    }

    private fun View.textOf(id: Int) = findViewById<EditText>(id).text.toString()
    private fun toast(text: Int) = Toast.makeText(this, text, Toast.LENGTH_SHORT).show()

    private companion object {
        const val ASK_AGAIN_MS = 30_000L
        const val SHOW_MS = 30_000L
        val worker: ExecutorService = Executors.newSingleThreadExecutor() // one for the process: an activity comes and goes
        const val NO_MASTER_PASSWORD = "clipitto-no-master-password" // PasswordKeeper::openPassword()
    }
}
