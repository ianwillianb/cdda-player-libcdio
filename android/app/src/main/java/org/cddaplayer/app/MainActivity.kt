package org.cddaplayer.app

import android.app.Activity
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.AudioAttributes
import android.media.MediaPlayer
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.view.Gravity
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import java.io.File
import java.util.concurrent.Executors

class MainActivity : Activity() {
    private data class AudioItem(val file: File) {
        val title: String get() = file.nameWithoutExtension.replace('_', ' ')
    }

    private val importer = Executors.newSingleThreadExecutor()
    private val mainHandler = Handler(Looper.getMainLooper())
    private val items = mutableListOf<AudioItem>()
    private var player: MediaPlayer? = null
    private var playerPrepared = false
    private var currentIndex = -1
    private var repeatAll = false
    private lateinit var display: TextView
    private lateinit var status: TextView
    private lateinit var itemList: ListView
    private lateinit var playButton: Button
    private lateinit var loadButton: Button

    private val progressUpdater = object : Runnable {
        override fun run() {
            val activePlayer = player
            if (activePlayer != null && activePlayer.isPlaying) {
                display.text = displayText(activePlayer.currentPosition, activePlayer.duration)
                mainHandler.postDelayed(this, 500)
            }
        }
    }

    external fun nativePrepare(
        selectedPath: String,
        importDirectory: String,
        outputDirectory: String
    ): Array<String>

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        createInterface()
    }

    override fun onDestroy() {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        player = null
        importer.shutdownNow()
        super.onDestroy()
    }

    private fun createInterface() {
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(24), dp(24), dp(24), dp(20))
            background = GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(Color.rgb(221, 220, 212), Color.rgb(166, 166, 157))
            ).apply { setStroke(dp(1), Color.rgb(112, 113, 105)) }
        }

        val header = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            orientation = LinearLayout.HORIZONTAL
        }
        header.addView(TextView(this).apply {
            text = "NOVA"
            textSize = 23f
            letterSpacing = 0.24f
            setTextColor(Color.rgb(48, 53, 47))
            setTypeface(typeface, Typeface.BOLD)
        }, LinearLayout.LayoutParams(0, dp(38), 1f))
        header.addView(TextView(this).apply {
            text = "DIGITAL AUDIO  /  CD-01"
            textSize = 10f
            letterSpacing = 0.08f
            gravity = Gravity.CENTER_VERTICAL or Gravity.END
            setTextColor(Color.rgb(74, 76, 69))
            setTypeface(typeface, Typeface.BOLD)
        })
        root.addView(header)

        display = TextView(this).apply {
            text = "TRACK --\n00:00  /  00:00"
            textSize = 21f
            letterSpacing = 0.05f
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(18), dp(12), dp(18), dp(12))
            setTextColor(Color.rgb(196, 227, 158))
            typeface = Typeface.MONOSPACE
            background = GradientDrawable(
                GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(Color.rgb(24, 34, 28), Color.rgb(12, 20, 15))
            ).apply {
                cornerRadius = dp(5).toFloat()
                setStroke(dp(2), Color.rgb(64, 68, 59))
            }
        }
        root.addView(display, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(118)
        ).apply { topMargin = dp(14) })

        loadButton = makeButton("LOAD AUDIO / IMAGE")
        root.addView(loadButton, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(46)
        ).apply { topMargin = dp(14) })
        loadButton.setOnClickListener { openDocumentPicker() }

        itemList = ListView(this).apply {
            dividerHeight = dp(1)
            divider = android.graphics.drawable.ColorDrawable(Color.rgb(133, 133, 125))
            selector = android.graphics.drawable.ColorDrawable(Color.argb(35, 60, 75, 55))
            isVerticalScrollBarEnabled = true
        }
        root.addView(itemList, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
        ).apply { topMargin = dp(8) })
        itemList.setOnItemClickListener { _, _, position, _ -> startPlayback(position) }

        val controls = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        controls.addView(makeButton("|◀").apply {
            setOnClickListener { previousTrack() }
        }, controlParams())
        playButton = makeButton("▶").apply {
            textSize = 20f
            setOnClickListener { togglePlayback() }
        }
        controls.addView(playButton, controlParams(1.2f))
        controls.addView(makeButton("■").apply {
            setOnClickListener { stopPlayback() }
        }, controlParams())
        controls.addView(makeButton("▶|").apply {
            setOnClickListener { nextTrack() }
        }, controlParams())
        root.addView(controls, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(54)
        ).apply { topMargin = dp(8) })

        val footer = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            orientation = LinearLayout.HORIZONTAL
        }
        val repeatButton = makeButton("REPEAT ALL")
        repeatButton.setOnClickListener {
            repeatAll = !repeatAll
            repeatButton.alpha = if (repeatAll) 1f else 0.68f
            status.text = if (repeatAll) "REPEAT ALL ENABLED" else "READY"
        }
        footer.addView(repeatButton, LinearLayout.LayoutParams(dp(132), dp(36)))
        status = TextView(this).apply {
            text = "READY"
            textSize = 10f
            letterSpacing = 0.08f
            gravity = Gravity.CENTER_VERTICAL or Gravity.END
            setTextColor(Color.rgb(64, 67, 60))
        }
        footer.addView(status, LinearLayout.LayoutParams(0, dp(36), 1f))
        root.addView(footer)
        setContentView(root)
    }

    private fun makeButton(label: String): Button = Button(this).apply {
        text = label
        isAllCaps = false
        setTextColor(Color.rgb(47, 50, 44))
        setTypeface(typeface, Typeface.BOLD)
        background = GradientDrawable(
            GradientDrawable.Orientation.TOP_BOTTOM,
            intArrayOf(Color.rgb(247, 246, 239), Color.rgb(196, 196, 187))
        ).apply {
            cornerRadius = dp(5).toFloat()
            setStroke(dp(1), Color.rgb(117, 117, 108))
        }
        stateListAnimator = null
        elevation = 0f
    }

    private fun controlParams(weight: Float = 1f) =
        LinearLayout.LayoutParams(0, dp(50), weight).apply {
            marginStart = dp(5)
            marginEnd = dp(5)
        }

    private fun openDocumentPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        startActivityForResult(intent, REQUEST_OPEN_AUDIO)
    }

    @Deprecated("Use the Activity Result API when the Android UI is migrated.")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != REQUEST_OPEN_AUDIO || resultCode != RESULT_OK || data == null) {
            return
        }
        val uris = mutableListOf<Uri>()
        data.clipData?.let { clip ->
            for (index in 0 until clip.itemCount) {
                uris.add(clip.getItemAt(index).uri)
            }
        }
        if (uris.isEmpty()) data.data?.let(uris::add)
        if (uris.isNotEmpty()) importUris(uris)
    }

    private fun importUris(uris: List<Uri>) {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        player = null
        playerPrepared = false
        currentIndex = -1
        loadButton.isEnabled = false
        status.text = "IMPORTING..."
        importer.execute {
            try {
                val importDir = File(filesDir, "imports").apply {
                    deleteRecursively()
                    mkdirs()
                }
                val outputDir = File(cacheDir, "decoded-images").apply {
                    deleteRecursively()
                    mkdirs()
                }
                val copied = uris.map { uri ->
                    val name = queryDisplayName(uri)
                    val destination = File(importDir, name)
                    val input = contentResolver.openInputStream(uri)
                    requireNotNull(input) { "Could not read $name." }.use { source ->
                        destination.outputStream().use { output -> source.copyTo(output) }
                    }
                    destination
                }

                val prepared = mutableListOf<String>()
                copied.filter { it.extension.equals("cue", ignoreCase = true) }
                    .forEachIndexed { index, file ->
                        val cueOutput = File(outputDir, "cue-$index")
                        prepared += nativePrepare(
                            file.absolutePath, importDir.absolutePath, cueOutput.absolutePath
                        )
                    }
                copied.filter { it.extension.equals("iso", ignoreCase = true) }
                    .forEachIndexed { index, file ->
                        val isoOutput = File(outputDir, "iso-$index")
                        prepared += nativePrepare(
                            file.absolutePath, importDir.absolutePath, isoOutput.absolutePath
                        )
                    }
                copied.filter {
                    it.extension.lowercase() in setOf("wav", "mp3", "flac")
                }.forEach { prepared += it.absolutePath }

                require(prepared.isNotEmpty()) {
                    "Select WAV, MP3, FLAC, an ISO with audio files, or a CUE and its BIN together."
                }
                runOnUiThread {
                    player?.release()
                    player = null
                    items.clear()
                    items += prepared.map { AudioItem(File(it)) }
                    itemList.adapter = ArrayAdapter(
                        this,
                        android.R.layout.simple_list_item_1,
                        items.mapIndexed { index, item -> "%02d   %s".format(index + 1, item.title) }
                    )
                    currentIndex = -1
                    playButton.text = "▶"
                    display.text = "DISC READY\n${items.size} AUDIO TRACK(S)"
                    status.text = "READY"
                    loadButton.isEnabled = true
                }
            } catch (error: Exception) {
                runOnUiThread {
                    status.text = error.message ?: "IMPORT FAILED"
                    loadButton.isEnabled = true
                }
            }
        }
    }

    private fun queryDisplayName(uri: Uri): String {
        var name: String? = null
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)
            ?.use { cursor ->
                if (cursor.moveToFirst()) {
                    name = cursor.getString(0)
                }
            }
        val safeName = File(name ?: "audio-${System.currentTimeMillis()}").name
        require(safeName.isNotBlank()) { "The selected file has no name." }
        return safeName
    }

    private fun startPlayback(index: Int) {
        if (index !in items.indices) return
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        currentIndex = index
        playerPrepared = false
        playButton.text = "Ⅱ"
        display.text = "TRACK %02d\nLOADING...".format(index + 1)
        status.text = "LOADING"
        val newPlayer = MediaPlayer()
        player = newPlayer
        newPlayer.setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
        )
        newPlayer.setOnPreparedListener { readyPlayer ->
            playerPrepared = true
            readyPlayer.start()
            status.text = "PLAYING"
            display.text = displayText(0, readyPlayer.duration)
            mainHandler.post(progressUpdater)
        }
        newPlayer.setOnCompletionListener {
            if (currentIndex + 1 < items.size) {
                startPlayback(currentIndex + 1)
            } else if (repeatAll && items.isNotEmpty()) {
                startPlayback(0)
            } else {
                stopPlayback()
                status.text = "DISC FINISHED"
            }
        }
        newPlayer.setOnErrorListener { _, _, _ ->
            playerPrepared = false
            newPlayer.release()
            player = null
            status.text = "UNSUPPORTED OR DAMAGED AUDIO"
            playButton.text = "▶"
            true
        }
        try {
            newPlayer.setDataSource(items[index].file.absolutePath)
            newPlayer.prepareAsync()
        } catch (error: Exception) {
            newPlayer.release()
            player = null
            playerPrepared = false
            status.text = error.message ?: "COULD NOT PLAY FILE"
            playButton.text = "▶"
        }
    }

    private fun togglePlayback() {
        val activePlayer = player
        if (activePlayer?.isPlaying == true) {
            activePlayer.pause()
            playButton.text = "▶"
            status.text = "PAUSED"
            mainHandler.removeCallbacks(progressUpdater)
        } else if (activePlayer != null && !playerPrepared) {
            status.text = "LOADING"
        } else if (activePlayer != null && playerPrepared && currentIndex >= 0) {
            activePlayer.start()
            playButton.text = "Ⅱ"
            status.text = "PLAYING"
            mainHandler.post(progressUpdater)
        } else if (items.isNotEmpty()) {
            startPlayback(if (currentIndex >= 0) currentIndex else 0)
        }
    }

    private fun stopPlayback() {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        player = null
        playerPrepared = false
        currentIndex = -1
        playButton.text = "▶"
        display.text = "TRACK --\n00:00  /  00:00"
        status.text = "STOPPED"
    }

    private fun previousTrack() {
        if (items.isEmpty()) return
        val previous = when {
            currentIndex < 0 -> 0
            currentIndex == 0 -> items.lastIndex
            else -> currentIndex - 1
        }
        startPlayback(previous)
    }

    private fun nextTrack() {
        if (items.isEmpty()) return
        startPlayback(if (currentIndex < 0 || currentIndex == items.lastIndex) 0 else currentIndex + 1)
    }

    private fun displayText(positionMs: Int, durationMs: Int): String {
        val elapsed = formatTime(positionMs / 1000)
        val remaining = formatTime(((durationMs - positionMs).coerceAtLeast(0)) / 1000)
        return "TRACK %02d\n%s  /  %s".format(
            (currentIndex + 1).coerceAtLeast(0),
            elapsed,
            remaining
        )
    }

    private fun formatTime(seconds: Int): String =
        "%02d:%02d".format(seconds / 60, seconds % 60)

    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).toInt()

    companion object {
        private const val REQUEST_OPEN_AUDIO = 4

        init {
            System.loadLibrary("audio_import")
        }
    }
}
