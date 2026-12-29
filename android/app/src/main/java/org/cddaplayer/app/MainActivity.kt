package org.cddaplayer.app

import android.app.Activity
import android.content.Intent
import android.content.SharedPreferences
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.media.AudioAttributes
import android.media.MediaMetadataRetriever
import android.media.MediaPlayer
import android.media.audiofx.Equalizer
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.provider.OpenableColumns
import android.util.Log
import android.view.Gravity
import android.view.Menu
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.widget.AdapterView
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.PopupMenu
import android.widget.SeekBar
import android.widget.Spinner
import android.widget.TextView
import java.io.File
import java.util.concurrent.Executors
import kotlin.random.Random

/**
 * Android receiver interface and playback coordinator.
 *
 * The activity owns the view hierarchy and user-visible playback state.
 * Local audio and radio use [MediaPlayer]; Android's platform [Equalizer] is
 * attached to the active media audio session. CUE/BIN and ISO parsing runs
 * through the native importer on a background executor, while view updates
 * are posted back to the main thread.
 */
class MainActivity : Activity() {
    /** File metadata cached beside its path for playlist and track-card rendering. */
    private data class AudioItem(
        val file: File,
        val title: String,
        val artist: String,
        val album: String,
        val bitrate: String
    ) {
        /** Non-empty artist and album labels, separated for compact display. */
        val detail: String
            get() = listOf(artist, album).filter(String::isNotBlank).joinToString("  ·  ")

        /** Audio type and optional encoded bitrate shown below the track title. */
        val format: String
            get() = listOf(file.extension.uppercase() + " AUDIO", bitrate)
                .filter(String::isNotBlank)
                .joinToString("  ·  ")
    }

    // Image imports mutate shared app/cache directories, so serialize them.
    private val importer = Executors.newSingleThreadExecutor()
    // Country, city, and station requests can overlap; per-query generations
    // below ensure only the latest result is allowed to update the screen.
    private val radioWorker = Executors.newFixedThreadPool(3)
    private val mainHandler = Handler(Looper.getMainLooper())
    private val items = mutableListOf<AudioItem>()
    private val shuffleQueue = mutableListOf<Int>()
    private val themedButtons = mutableListOf<Button>()
    private val themedLabels = mutableListOf<TextView>()
    private var countries = emptyList<RadioCountry>()
    private var states = emptyList<String>()
    private var cities = emptyList<String>()
    private var stations = emptyList<RadioStation>()
    private var selectedCountry: String? = null
    private var selectedState: String? = null
    private var selectedCity: String? = null
    private var currentRadioIndex = -1
    private var isRadioMode = false
    private var playingRadio = false
    private var shuffleEnabled = false
    private var volumeLevel = 0.72f
    private var eqPreset = "Flat"
    private var currentDurationMs = 0
    private var seeking = false
    private var countryRequestGeneration = 0
    private var stateRequestGeneration = 0
    private var cityRequestGeneration = 0
    private var stationRequestGeneration = 0
    private var countryTimeout: Runnable? = null
    private var stateTimeout: Runnable? = null
    private var cityTimeout: Runnable? = null
    private var stationTimeout: Runnable? = null
    private var radioRetryAction: (() -> Unit)? = null
    private lateinit var themes: List<PlayerTheme>
    private lateinit var currentTheme: PlayerTheme
    private lateinit var preferences: SharedPreferences
    private var player: MediaPlayer? = null
    private var equalizer: Equalizer? = null
    private var playerPrepared = false
    private var currentIndex = -1
    private var repeatAll = false

    private lateinit var display: TextView
    private lateinit var metadata: TextView
    private lateinit var status: TextView
    private lateinit var itemList: ListView
    private lateinit var playButton: Button
    private lateinit var stopButton: Button
    private lateinit var previousButton: Button
    private lateinit var nextButton: Button
    private lateinit var loadButton: Button
    private lateinit var modeButton: Button
    private lateinit var themeButton: Button
    private lateinit var repeatButton: Button
    private lateinit var panel: LinearLayout
    private lateinit var displayCard: LinearLayout
    private lateinit var emblem: TextView
    private lateinit var brandLabel: TextView
    private lateinit var productMark: TextView
    private lateinit var displayCaption: TextView
    private lateinit var libraryHeading: TextView
    private lateinit var libraryCount: TextView
    private lateinit var trackCard: LinearLayout
    private lateinit var trackTitle: TextView
    private lateinit var trackDetail: TextView
    private lateinit var trackFormat: TextView
    private lateinit var trackProgress: SeekBar
    private lateinit var elapsedLabel: TextView
    private lateinit var durationLabel: TextView
    private lateinit var spectrumMeter: SpectrumMeterView
    private lateinit var discArt: DiscArtView
    private lateinit var volumeDial: VolumeDialView
    private lateinit var volumeValue: TextView
    private lateinit var volumeLabel: TextView
    private lateinit var shuffleButton: Button
    private lateinit var soundButton: Button
    private lateinit var cityRetryButton: Button
    private lateinit var radioSelectors: LinearLayout
    private lateinit var countrySpinner: Spinner
    private lateinit var stateSpinner: Spinner
    private lateinit var citySpinner: Spinner

    // Poll local playback only while it is actually playing; a seek gesture
    // temporarily owns the progress bar and must not be overwritten.
    private val progressUpdater = object : Runnable {
        override fun run() {
            val activePlayer = player
            if (activePlayer != null && activePlayer.isPlaying) {
                if (!playingRadio) {
                    val position = activePlayer.currentPosition
                    currentDurationMs = activePlayer.duration.coerceAtLeast(0)
                    display.text = displayText(position, currentDurationMs)
                    if (!seeking && currentDurationMs > 0) {
                        trackProgress.progress = (
                            position.toLong() * trackProgress.max / currentDurationMs
                        ).toInt().coerceIn(0, trackProgress.max)
                        elapsedLabel.text = formatTime(position / 1000)
                        durationLabel.text = formatTime(currentDurationMs / 1000)
                    }
                }
                mainHandler.postDelayed(this, 500)
            }
        }
    }

    /**
     * Imports a CUE or ISO image through the JNI bridge.
     *
     * @param selectedPath Absolute path to the copied container file.
     * @param importDirectory Directory containing the selected file and related media.
     * @param outputDirectory Destination for extracted playable tracks.
     * @return Absolute paths to prepared files.
     * @throws IllegalArgumentException If native parsing or extraction fails.
     */
    external fun nativePrepare(
        selectedPath: String,
        importDirectory: String,
        outputDirectory: String
    ): Array<String>

    /** Restores preferences and creates the themed receiver screen. */
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        themes = ThemeCatalog.load(assets)
        preferences = getSharedPreferences("player-appearance", MODE_PRIVATE)
        val savedTheme = preferences.getString("theme", "graphite")
        currentTheme = themes.firstOrNull { it.id == savedTheme } ?: themes.first()
        volumeLevel = preferences.getFloat("volume", 0.72f).coerceIn(0f, 1f)
        shuffleEnabled = preferences.getBoolean("shuffle", false)
        eqPreset = preferences.getString("eq-preset", "Flat") ?: "Flat"
        createInterface()
        applyTheme(currentTheme, save = false)
    }

    /** Cancels UI timers and releases media/effect and worker resources. */
    override fun onDestroy() {
        mainHandler.removeCallbacks(progressUpdater)
        countryTimeout?.let { mainHandler.removeCallbacks(it) }
        stateTimeout?.let { mainHandler.removeCallbacks(it) }
        cityTimeout?.let { mainHandler.removeCallbacks(it) }
        stationTimeout?.let { mainHandler.removeCallbacks(it) }
        releaseEqualizer()
        player?.release()
        player = null
        importer.shutdownNow()
        radioWorker.shutdownNow()
        super.onDestroy()
    }

    /**
     * Constructs the receiver view hierarchy and wires its transport controls.
     *
     * Views are created programmatically so their dimensions and spacing can
     * use density-aware values consistently across Android screen sizes.
     */
    private fun createInterface() {
        val baseLeft = dp(20)
        val baseTop = dp(14)
        val baseRight = dp(20)
        val baseBottom = dp(14)
        panel = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(baseLeft, baseTop, baseRight, baseBottom)
            background = panelBackground(currentTheme)
        }
        applySystemBarInsets(panel, baseLeft, baseTop, baseRight, baseBottom)

        val header = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            orientation = LinearLayout.HORIZONTAL
        }
        emblem = TextView(this).apply {
            text = "N"
            textSize = 19f
            gravity = Gravity.CENTER
            setTextColor(contrastingText(Color.parseColor(currentTheme.accent)))
            typeface = Typeface.create("sans-serif", Typeface.BOLD)
            background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.parseColor(currentTheme.accent))
                setStroke(dp(1), Color.parseColor(currentTheme.border))
            }
        }
        header.addView(emblem, LinearLayout.LayoutParams(dp(42), dp(42)).apply {
            marginEnd = dp(12)
        })
        val identity = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
        }
        brandLabel = TextView(this).apply {
            text = "NOVA"
            textSize = 21f
            letterSpacing = 0.18f
            setTextColor(Color.parseColor(currentTheme.text))
            typeface = Typeface.create("sans-serif", Typeface.BOLD)
        }
        identity.addView(brandLabel)
        productMark = TextView(this).apply {
            text = "CD-01  ·  DIGITAL AUDIO"
            textSize = 9f
            letterSpacing = 0.12f
            setTextColor(Color.parseColor(currentTheme.text))
            alpha = 0.76f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        }
        identity.addView(productMark)
        header.addView(identity, LinearLayout.LayoutParams(0, dp(46), 1f))
        themeButton = makeButton("THEME  ▾").apply {
            textSize = 10f
            minWidth = dp(88)
            minHeight = dp(40)
        }
        themeButton.setOnClickListener { showThemeMenu() }
        header.addView(themeButton, LinearLayout.LayoutParams(dp(100), dp(40)).apply {
            marginStart = dp(8)
        })
        panel.addView(header)

        displayCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(16), dp(12), dp(16), dp(12))
            background = lcdBackground()
        }
        displayCaption = TextView(this).apply {
            text = "NOW PLAYING  ·  DISC"
            textSize = 9f
            letterSpacing = 0.16f
            setTextColor(Color.parseColor(currentTheme.lcdText))
            alpha = 0.72f
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        }
        displayCard.addView(displayCaption)
        display = TextView(this).apply {
            text = "TRACK --\n00:00  /  00:00"
            textSize = 23f
            letterSpacing = 0.02f
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(3), 0, dp(2))
            setTextColor(Color.parseColor(currentTheme.lcdText))
            typeface = Typeface.create("monospace", Typeface.NORMAL)
            includeFontPadding = false
        }
        spectrumMeter = SpectrumMeterView(this).apply {
            setPalette(Color.parseColor(currentTheme.accent), Color.parseColor(currentTheme.border))
        }
        val lcdReadout = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        lcdReadout.addView(spectrumMeter, LinearLayout.LayoutParams(dp(66), dp(48)).apply {
            marginEnd = dp(12)
        })
        lcdReadout.addView(display, LinearLayout.LayoutParams(0, dp(58), 1f))
        displayCard.addView(lcdReadout)
        metadata = TextView(this).apply {
            text = "Ready when you are"
            textSize = 11f
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            setTextColor(Color.parseColor(currentTheme.lcdText))
            alpha = 0.82f
        }
        displayCard.addView(metadata)
        panel.addView(displayCard, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(138)
        ).apply { topMargin = dp(16) })

        val sourceRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        modeButton = makeButton("DISC  /  RADIO").apply {
            textSize = 10f
            minHeight = dp(44)
        }
        sourceRow.addView(modeButton, LinearLayout.LayoutParams(0, dp(44), 1f))
        loadButton = makeButton("OPEN FILES").apply {
            textSize = 10f
            minHeight = dp(44)
        }
        sourceRow.addView(loadButton, LinearLayout.LayoutParams(0, dp(44), 1f).apply {
            marginStart = dp(8)
        })
        panel.addView(sourceRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(44)
        ).apply { topMargin = dp(12) })
        modeButton.setOnClickListener { setRadioMode(!isRadioMode) }
        loadButton.setOnClickListener { openDocumentPicker() }

        radioSelectors = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            visibility = View.GONE
        }
        countrySpinner = makeSpinner()
        stateSpinner = makeSpinner().apply { isEnabled = false }
        citySpinner = makeSpinner().apply { isEnabled = false }
        fun radioField(label: String, spinner: Spinner): LinearLayout {
            val labelView = TextView(this).apply {
                text = label
                textSize = 9f
                letterSpacing = 0.12f
                setTextColor(Color.parseColor(currentTheme.text))
                alpha = 0.8f
                typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            }
            themedLabels += labelView
            return LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                addView(labelView)
                addView(spinner, LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, dp(44)
                ).apply { topMargin = dp(3) })
            }
        }
        radioSelectors.addView(radioField("COUNTRY", countrySpinner),
            LinearLayout.LayoutParams(0, dp(64), 1f).apply { marginEnd = dp(4) })
        radioSelectors.addView(radioField("STATE", stateSpinner),
            LinearLayout.LayoutParams(0, dp(64), 1f).apply { marginStart = dp(2); marginEnd = dp(2) })
        radioSelectors.addView(radioField("CITY", citySpinner),
            LinearLayout.LayoutParams(0, dp(64), 1f).apply { marginStart = dp(4) })
        panel.addView(radioSelectors, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(64)
        ).apply { topMargin = dp(12) })
        configureRadioSpinners()
        cityRetryButton = makeButton("RETRY CITY SEARCH").apply {
            textSize = 9f
            visibility = View.GONE
            setOnClickListener { radioRetryAction?.invoke() }
        }
        panel.addView(cityRetryButton, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(38)
        ).apply { topMargin = dp(5) })

        trackCard = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(12), dp(10), dp(12), dp(10))
            background = trackCardBackground(currentTheme)
        }
        discArt = DiscArtView(this)
        trackCard.addView(discArt, LinearLayout.LayoutParams(dp(74), dp(74)).apply {
            marginEnd = dp(12)
        })
        val trackInfo = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
        }
        trackTitle = TextView(this).apply {
            text = "Nothing playing"
            textSize = 15f
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            typeface = Typeface.create("sans-serif", Typeface.BOLD)
            setTextColor(Color.parseColor(currentTheme.text))
        }
        trackDetail = TextView(this).apply {
            text = "Select a track or station"
            textSize = 12f
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            setTextColor(Color.parseColor(currentTheme.text))
            alpha = 0.82f
        }
        trackFormat = TextView(this).apply {
            text = "DIGITAL AUDIO"
            textSize = 9f
            letterSpacing = 0.08f
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
            setTextColor(Color.parseColor(currentTheme.text))
            alpha = 0.68f
        }
        trackInfo.addView(trackTitle)
        trackInfo.addView(trackDetail, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = dp(3) })
        trackInfo.addView(trackFormat, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = dp(3) })
        val trackTimeline = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        elapsedLabel = TextView(this).apply {
            text = "00:00"
            textSize = 9f
            setTextColor(Color.parseColor(currentTheme.text))
        }
        durationLabel = TextView(this).apply {
            text = "00:00"
            textSize = 9f
            setTextColor(Color.parseColor(currentTheme.text))
        }
        trackProgress = SeekBar(this).apply {
            max = 1000
            progress = 0
            progressTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(currentTheme.accent)
            )
            progressBackgroundTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(currentTheme.border)
            )
            thumbTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(currentTheme.accent)
            )
        }
        trackTimeline.addView(elapsedLabel)
        trackTimeline.addView(trackProgress, LinearLayout.LayoutParams(0, dp(32), 1f).apply {
            marginStart = dp(7)
            marginEnd = dp(7)
        })
        trackTimeline.addView(durationLabel)
        trackInfo.addView(trackTimeline)
        trackCard.addView(trackInfo, LinearLayout.LayoutParams(0, dp(90), 1f))
        panel.addView(trackCard, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(112)
        ).apply { topMargin = dp(10) })
        trackProgress.setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
            override fun onProgressChanged(seekBar: SeekBar, progress: Int, fromUser: Boolean) {
                if (fromUser && currentDurationMs > 0) {
                    val position = currentDurationMs.toLong() * progress / 1000
                    elapsedLabel.text = formatTime((position / 1000).toInt())
                }
            }

            override fun onStartTrackingTouch(seekBar: SeekBar) {
                seeking = true
            }

            override fun onStopTrackingTouch(seekBar: SeekBar) {
                if (playerPrepared && !playingRadio && currentDurationMs > 0) {
                    player?.seekTo(currentDurationMs * seekBar.progress / 1000)
                }
                seeking = false
            }
        })

        val libraryHeader = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        libraryHeading = TextView(this).apply {
            text = "YOUR LIBRARY"
            textSize = 10f
            letterSpacing = 0.14f
            typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
            setTextColor(Color.parseColor(currentTheme.text))
        }
        libraryCount = TextView(this).apply {
            text = "0 ITEMS"
            textSize = 9f
            letterSpacing = 0.08f
            gravity = Gravity.END or Gravity.CENTER_VERTICAL
            setTextColor(Color.parseColor(currentTheme.text))
            alpha = 0.72f
        }
        libraryHeader.addView(libraryHeading, LinearLayout.LayoutParams(0, dp(24), 1f))
        libraryHeader.addView(libraryCount, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, dp(24)
        ))
        panel.addView(libraryHeader, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(24)
        ).apply { topMargin = dp(8) })

        itemList = ListView(this).apply {
            dividerHeight = dp(1)
            divider = android.graphics.drawable.ColorDrawable(Color.parseColor(currentTheme.border))
            selector = android.graphics.drawable.ColorDrawable(Color.argb(28, 255, 255, 255))
            isVerticalScrollBarEnabled = true
            background = listBackground(currentTheme)
            setPadding(0, dp(4), 0, dp(4))
        }
        panel.addView(itemList, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
        ).apply { topMargin = dp(4) })
        itemList.setOnItemClickListener { _, _, position, _ ->
            if (isRadioMode) playRadioStation(position) else startPlayback(position)
        }

        val controlDeck = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val controlColumn = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val controls = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        previousButton = makeButton("|◀").apply {
            textSize = 16f
            setOnClickListener { previousTrack() }
        }
        controls.addView(previousButton, controlParams())
        playButton = makeButton("▶").apply {
            textSize = 21f
            setOnClickListener { togglePlayback() }
        }
        controls.addView(playButton, controlParams(1.2f))
        stopButton = makeButton("■").apply {
            textSize = 17f
            setOnClickListener { stopPlayback() }
        }
        controls.addView(stopButton, controlParams())
        nextButton = makeButton("▶|").apply {
            textSize = 16f
            setOnClickListener { nextTrack() }
        }
        controls.addView(nextButton, controlParams())
        controlColumn.addView(controls, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(52)
        ))

        val features = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        repeatButton = makeButton("REPEAT ALL").apply {
            textSize = 8f
            minHeight = dp(36)
        }
        repeatButton.setOnClickListener {
            repeatAll = !repeatAll
            applyTheme(currentTheme, save = false)
            status.text = if (repeatAll) "REPEAT ALL ENABLED" else "READY"
        }
        features.addView(repeatButton, LinearLayout.LayoutParams(0, dp(36), 1f).apply {
            marginEnd = dp(4)
        })
        shuffleButton = makeButton("SHUFFLE").apply { textSize = 8f }
        shuffleButton.setOnClickListener {
            shuffleEnabled = !shuffleEnabled
            shuffleQueue.clear()
            if (shuffleEnabled) {
                shuffleQueue += items.indices.filter { it != currentIndex }.shuffled()
            }
            preferences.edit().putBoolean("shuffle", shuffleEnabled).apply()
            applyTheme(currentTheme, save = false)
            status.text = if (shuffleEnabled) "SHUFFLE ENABLED" else "SHUFFLE DISABLED"
        }
        features.addView(shuffleButton, LinearLayout.LayoutParams(0, dp(36), 0.82f).apply {
            marginStart = dp(4)
            marginEnd = dp(4)
        })
        soundButton = makeButton("EQ  ·  ${eqPreset.uppercase()}").apply {
            textSize = 8f
            setOnClickListener { showSoundMenu() }
        }
        features.addView(soundButton, LinearLayout.LayoutParams(0, dp(36), 1.25f).apply {
            marginStart = dp(4)
        })
        controlColumn.addView(features, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(36)
        ).apply { topMargin = dp(7) })

        volumeDial = VolumeDialView(this).apply {
            volume = volumeLevel
            setAccent(Color.parseColor(currentTheme.accent))
            onVolumeChanged = { value ->
                volumeLevel = value
                player?.setVolume(value, value)
                volumeValue.text = "${(value * 100).toInt()}%"
            }
        }
        volumeDial.onVolumeCommitted = { value ->
            preferences.edit().putFloat("volume", value).apply()
        }
        val volumeColumn = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
        }
        volumeLabel = TextView(this).apply {
            text = "VOLUME"
            textSize = 9f
            letterSpacing = 0.12f
            gravity = Gravity.CENTER
            setTextColor(Color.parseColor(currentTheme.text))
            alpha = 0.8f
        }
        themedLabels += volumeLabel
        volumeColumn.addView(volumeLabel, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(18)
        ))
        volumeColumn.addView(volumeDial, LinearLayout.LayoutParams(dp(104), dp(104)))
        volumeValue = TextView(this).apply {
            text = "${(volumeLevel * 100).toInt()}%"
            textSize = 9f
            gravity = Gravity.CENTER
            setTextColor(Color.parseColor(currentTheme.text))
        }
        volumeColumn.addView(volumeValue, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(18)
        ))
        controlDeck.addView(controlColumn, LinearLayout.LayoutParams(0, dp(104), 1f).apply {
            marginEnd = dp(8)
        })
        controlDeck.addView(volumeColumn, LinearLayout.LayoutParams(dp(112), dp(140)))
        panel.addView(controlDeck, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(140)
        ).apply { topMargin = dp(12) })

        val footer = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            orientation = LinearLayout.HORIZONTAL
        }
        status = TextView(this).apply {
            text = "READY"
            textSize = 9f
            letterSpacing = 0.12f
            gravity = Gravity.CENTER_VERTICAL or Gravity.END
            setTextColor(Color.parseColor(currentTheme.text))
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
        }
        footer.addView(status, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(26)
        ))
        panel.addView(footer, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(26)
        ).apply { topMargin = dp(6) })

        setContentView(panel)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            panel.requestApplyInsets()
        }
    }

    private fun applySystemBarInsets(
        root: View,
        baseLeft: Int,
        baseTop: Int,
        baseRight: Int,
        baseBottom: Int
    ) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return

        window.setDecorFitsSystemWindows(false)
        root.setOnApplyWindowInsetsListener { view, insets ->
            val bars = insets.getInsets(
                WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout()
            )
            view.setPadding(
                baseLeft + bars.left,
                baseTop + bars.top,
                baseRight + bars.right,
                baseBottom + bars.bottom
            )
            insets
        }
    }

    private fun panelBackground(theme: PlayerTheme) = BrushedMetalDrawable(
        Color.parseColor(theme.panelTop),
        Color.parseColor(theme.panelBottom),
        Color.parseColor(theme.border)
    )

    private fun lcdBackground(theme: PlayerTheme = currentTheme) = GradientDrawable(
        GradientDrawable.Orientation.TOP_BOTTOM,
        intArrayOf(Color.parseColor(theme.lcdTop), Color.parseColor(theme.lcdBottom))
    ).apply {
        cornerRadius = dp(5).toFloat()
        setStroke(dp(2), Color.parseColor(theme.border))
    }

    private fun buttonBackground(theme: PlayerTheme) = GradientDrawable(
        GradientDrawable.Orientation.TOP_BOTTOM,
        intArrayOf(
            mixColor(Color.parseColor(theme.buttonTop), Color.parseColor(theme.panelTop), 0.12f),
            mixColor(Color.parseColor(theme.buttonBottom), Color.parseColor(theme.panelBottom), 0.16f)
        )
    ).apply {
        cornerRadius = dp(9).toFloat()
        setStroke(dp(1), Color.parseColor(theme.border))
    }

    private fun primaryButtonBackground(theme: PlayerTheme) = GradientDrawable().apply {
        cornerRadius = dp(12).toFloat()
        setColor(Color.parseColor(theme.accent))
        setStroke(dp(1), Color.parseColor(theme.border))
    }

    private fun transportButtonBackground(fill: String, edge: String) = GradientDrawable().apply {
        cornerRadius = dp(11).toFloat()
        setColor(Color.parseColor(fill))
        setStroke(dp(2), Color.parseColor(edge))
    }

    private fun listBackground(theme: PlayerTheme) = GradientDrawable().apply {
        cornerRadius = dp(10).toFloat()
        setColor(mixColor(Color.parseColor(theme.panelTop), Color.parseColor(theme.panelBottom), 0.24f))
        setStroke(dp(1), Color.parseColor(theme.border))
    }

    private fun trackCardBackground(theme: PlayerTheme) = GradientDrawable(
        GradientDrawable.Orientation.TOP_BOTTOM,
        intArrayOf(
            mixColor(Color.parseColor(theme.panelTop), Color.parseColor(theme.buttonTop), 0.34f),
            mixColor(Color.parseColor(theme.panelBottom), Color.parseColor(theme.buttonBottom), 0.3f)
        )
    ).apply {
        cornerRadius = dp(12).toFloat()
        setStroke(dp(1), Color.parseColor(theme.accent))
    }

    private fun makeButton(label: String): Button {
        val button = Button(this).apply {
            text = label
            isAllCaps = false
            setTextColor(Color.parseColor(currentTheme.text))
            typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
            letterSpacing = 0.04f
            gravity = Gravity.CENTER
            setPadding(dp(10), 0, dp(10), 0)
            minWidth = 0
            minHeight = dp(42)
            background = buttonBackground(currentTheme)
            stateListAnimator = null
            elevation = 0f
        }
        themedButtons += button
        return button
    }

    /** Displays the bundled palettes and applies the selected theme immediately. */
    private fun showThemeMenu() {
        val menu = PopupMenu(this, themeButton)
        themes.forEachIndexed { index, theme ->
            menu.menu.add(Menu.NONE, index, index, theme.name)
                .isChecked = theme.id == currentTheme.id
        }
        menu.setOnMenuItemClickListener { item ->
            themes.getOrNull(item.itemId)?.let { applyTheme(it) }
            true
        }
        menu.show()
    }

    /** Displays the supported system-equalizer presets. */
    private fun showSoundMenu() {
        val presets = listOf("Flat", "Bass Boost", "Warm", "Vocal", "Bright")
        val menu = PopupMenu(this, soundButton)
        presets.forEachIndexed { index, preset ->
            menu.menu.add(0, index, index, preset).isChecked = preset == eqPreset
        }
        menu.setOnMenuItemClickListener { item ->
            presets.getOrNull(item.itemId)?.let(::applySoundPreset)
            true
        }
        menu.show()
    }

    /**
     * Saves the requested sound preset and applies it to the prepared audio session.
     * A device may have no platform Equalizer or may reject its configuration.
     */
    private fun applySoundPreset(preset: String) {
        eqPreset = preset
        soundButton.text = "EQ  ·  ${preset.uppercase()}"
        preferences.edit().putString("eq-preset", preset).apply()
        applyTheme(currentTheme, save = false)
        if (playerPrepared) {
            if (!configureEqualizer()) {
                status.text = "SOUND PRESET UNAVAILABLE ON THIS DEVICE"
            } else {
                status.text = "SOUND PRESET  ·  ${preset.uppercase()}"
            }
        } else {
            status.text = "SOUND PRESET  ·  ${preset.uppercase()} · READY"
        }
    }

    /**
     * Reconfigures Android's equalizer bands for the active MediaPlayer session.
     *
     * Center frequencies are converted from millihertz to hertz before mapping
     * them to a preset curve. Requested band levels are clamped to the device's
     * reported range because available bands and gain limits are hardware-specific.
     *
     * @return True when flat playback or an enabled preset is available.
     */
    private fun configureEqualizer(): Boolean {
        releaseEqualizer()
        if (eqPreset == "Flat") return true
        val activePlayer = player ?: return false
        var createdEffect: Equalizer? = null
        try {
            val effect = Equalizer(0, activePlayer.audioSessionId)
            createdEffect = effect
            val range = effect.bandLevelRange
            for (index in 0 until effect.numberOfBands.toInt()) {
                val band = index.toShort()
                // Android reports center frequencies in millihertz and band
                // levels in millibels; convert frequency for readable thresholds.
                val frequencyHz = effect.getCenterFreq(band) / 1000
                val level = when (eqPreset) {
                    "Bass Boost" -> when {
                        frequencyHz < 160 -> 650
                        frequencyHz < 500 -> 350
                        else -> 0
                    }
                    "Warm" -> when {
                        frequencyHz < 250 -> 350
                        frequencyHz > 7_000 -> -180
                        else -> 80
                    }
                    "Vocal" -> when {
                        frequencyHz in 500..4_000 -> 380
                        frequencyHz < 180 -> -160
                        else -> 0
                    }
                    "Bright" -> when {
                        frequencyHz > 3_000 -> 360
                        frequencyHz < 150 -> -120
                        else -> 0
                    }
                    else -> 0
                }
                effect.setBandLevel(
                    band,
                    level.coerceIn(range[0].toInt(), range[1].toInt()).toShort()
                )
            }
            effect.enabled = true
            equalizer = effect
            return true
        } catch (error: Exception) {
            createdEffect?.release()
            Log.w(TAG, "Could not enable equalizer preset $eqPreset", error)
            status.text = "SOUND PRESET UNAVAILABLE ON THIS DEVICE"
            return false
        }
    }

    /** Releases the effect before its player/audio session is replaced or stopped. */
    private fun releaseEqualizer() {
        equalizer?.release()
        equalizer = null
    }

    /**
     * Applies one palette to the receiver panel, LCD, artwork, and controls.
     * @param theme Complete palette loaded by [ThemeCatalog].
     * @param save Whether the selected stable theme ID should be persisted.
     */
    private fun applyTheme(theme: PlayerTheme, save: Boolean = true) {
        currentTheme = theme
        if (::panel.isInitialized) panel.background = panelBackground(theme)
        if (::displayCard.isInitialized) displayCard.background = lcdBackground(theme)
        if (::trackCard.isInitialized) trackCard.background = trackCardBackground(theme)
        if (::display.isInitialized) {
            display.setTextColor(Color.parseColor(theme.lcdText))
        }
        if (::emblem.isInitialized) {
            emblem.background = GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.parseColor(theme.accent))
                setStroke(dp(1), Color.parseColor(theme.border))
            }
            emblem.setTextColor(contrastingText(Color.parseColor(theme.accent)))
        }
        if (::brandLabel.isInitialized) brandLabel.setTextColor(Color.parseColor(theme.text))
        if (::productMark.isInitialized) productMark.setTextColor(Color.parseColor(theme.text))
        if (::displayCaption.isInitialized) displayCaption.setTextColor(Color.parseColor(theme.lcdText))
        if (::metadata.isInitialized) metadata.setTextColor(Color.parseColor(theme.lcdText))
        if (::libraryHeading.isInitialized) libraryHeading.setTextColor(Color.parseColor(theme.text))
        if (::libraryCount.isInitialized) libraryCount.setTextColor(Color.parseColor(theme.text))
        if (::trackTitle.isInitialized) trackTitle.setTextColor(Color.parseColor(theme.text))
        if (::trackDetail.isInitialized) trackDetail.setTextColor(Color.parseColor(theme.text))
        if (::trackFormat.isInitialized) trackFormat.setTextColor(Color.parseColor(theme.text))
        if (::elapsedLabel.isInitialized) elapsedLabel.setTextColor(Color.parseColor(theme.text))
        if (::durationLabel.isInitialized) durationLabel.setTextColor(Color.parseColor(theme.text))
        if (::volumeValue.isInitialized) volumeValue.setTextColor(Color.parseColor(theme.text))
        themedLabels.forEach { it.setTextColor(Color.parseColor(theme.text)) }
        if (::status.isInitialized) status.setTextColor(Color.parseColor(theme.text))
        if (::discArt.isInitialized) discArt.setAccent(Color.parseColor(theme.accent))
        if (::spectrumMeter.isInitialized) {
            spectrumMeter.setPalette(
                Color.parseColor(theme.accent),
                Color.parseColor(theme.border)
            )
        }
        if (::volumeDial.isInitialized) volumeDial.setAccent(Color.parseColor(theme.accent))
        if (::trackProgress.isInitialized) {
            trackProgress.progressTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.accent)
            )
            trackProgress.progressBackgroundTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.border)
            )
            trackProgress.thumbTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.accent)
            )
        }
        themedButtons.forEach { button ->
            val primary = button === playButton
            val selected = button === repeatButton && repeatAll
                || button === shuffleButton && shuffleEnabled
                || button === soundButton && eqPreset != "Flat"
            button.background = when {
                primary -> transportButtonBackground("#173d25", "#4abb69")
                button === stopButton -> transportButtonBackground("#49221d", "#e06151")
                selected -> primaryButtonBackground(theme)
                else -> buttonBackground(theme)
            }
            button.setTextColor(
                when {
                    primary -> Color.rgb(146, 255, 159)
                    button === stopButton -> Color.rgb(255, 145, 127)
                    selected -> contrastingText(Color.parseColor(theme.accent))
                    else -> Color.parseColor(theme.text)
                }
            )
        }
        if (::countrySpinner.isInitialized) {
            countrySpinner.backgroundTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.border)
            )
            stateSpinner.backgroundTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.border)
            )
            citySpinner.backgroundTintList = android.content.res.ColorStateList.valueOf(
                Color.parseColor(theme.border)
            )
        }
        if (::itemList.isInitialized) {
            itemList.background = listBackground(theme)
            itemList.divider = android.graphics.drawable.ColorDrawable(Color.parseColor(theme.border))
            itemList.selector = android.graphics.drawable.ColorDrawable(
                Color.argb(42, Color.red(Color.parseColor(theme.accent)),
                    Color.green(Color.parseColor(theme.accent)),
                    Color.blue(Color.parseColor(theme.accent)))
            )
            if (isRadioMode) refreshRadioList() else refreshLocalList()
        }
        if (save) preferences.edit().putString("theme", theme.id).apply()

        window.statusBarColor = Color.parseColor(theme.panelTop)
        window.navigationBarColor = Color.parseColor(theme.panelBottom)
        val lightSystemBars = Color.luminance(Color.parseColor(theme.panelTop)) > 0.52f
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            val lightBars = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
                WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS
            val appearance = if (lightSystemBars) {
                lightBars
            } else {
                0
            }
            window.insetsController?.setSystemBarsAppearance(appearance, lightBars)
        } else {
            @Suppress("DEPRECATION")
            window.decorView.systemUiVisibility = if (lightSystemBars) {
                View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
            } else {
                0
            }
        }
    }

    private fun makeSpinner() = Spinner(this).apply {
        setPadding(dp(10), 0, dp(8), 0)
    }

    private fun mixColor(first: Int, second: Int, amount: Float): Int {
        val inverse = 1f - amount
        return Color.rgb(
            (Color.red(first) * inverse + Color.red(second) * amount).toInt(),
            (Color.green(first) * inverse + Color.green(second) * amount).toInt(),
            (Color.blue(first) * inverse + Color.blue(second) * amount).toInt()
        )
    }

    private fun contrastingText(background: Int): Int =
        if (Color.luminance(background) > 0.48f) Color.rgb(25, 30, 27) else Color.WHITE

    private fun controlParams(weight: Float = 1f) =
        LinearLayout.LayoutParams(0, dp(48), weight).apply {
            marginStart = dp(5)
            marginEnd = dp(5)
        }

    /** Connects country/state/city selections to cancellable, generation-checked searches. */
    private fun configureRadioSpinners() {
        countrySpinner.adapter = spinnerAdapter(listOf("Choose country"))
        stateSpinner.adapter = spinnerAdapter(listOf("Choose state"))
        citySpinner.adapter = spinnerAdapter(listOf("All cities"))
        countrySpinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onNothingSelected(parent: AdapterView<*>?) = Unit

            override fun onItemSelected(
                parent: AdapterView<*>?,
                view: View?,
                position: Int,
                id: Long
            ) {
                val selected = countries.getOrNull(position - 1)
                val country = selected?.name
                if (country == selectedCountry) return
                stateRequestGeneration++
                cityRequestGeneration++
                stationRequestGeneration++
                stateTimeout?.let { mainHandler.removeCallbacks(it) }
                cityTimeout?.let { mainHandler.removeCallbacks(it) }
                stationTimeout?.let { mainHandler.removeCallbacks(it) }
                stateTimeout = null
                cityTimeout = null
                stationTimeout = null
                radioRetryAction = null
                cityRetryButton.visibility = View.GONE
                stopPlayback()
                selectedCountry = country
                selectedState = null
                selectedCity = null
                states = emptyList()
                cities = emptyList()
                stations = emptyList()
                currentRadioIndex = -1
                refreshRadioList()
                stateSpinner.isEnabled = false
                stateSpinner.adapter = spinnerAdapter(listOf("Choose state"))
                citySpinner.isEnabled = false
                citySpinner.adapter = spinnerAdapter(listOf("All cities"))
                status.text = if (country == null) "CHOOSE A COUNTRY" else "LOADING STATES"
                if (country != null) loadStates(country)
            }
        }
        stateSpinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onNothingSelected(parent: AdapterView<*>?) = Unit

            override fun onItemSelected(
                parent: AdapterView<*>?,
                view: View?,
                position: Int,
                id: Long
            ) {
                val state = if (position > 0) {
                    parent?.getItemAtPosition(position)?.toString()?.takeIf { it in states }
                } else {
                    null
                }
                if (state == selectedState) return
                cityRequestGeneration++
                stationRequestGeneration++
                cityTimeout?.let { mainHandler.removeCallbacks(it) }
                stationTimeout?.let { mainHandler.removeCallbacks(it) }
                cityTimeout = null
                stationTimeout = null
                radioRetryAction = null
                cityRetryButton.visibility = View.GONE
                stopPlayback()
                selectedState = state
                selectedCity = null
                cities = emptyList()
                stations = emptyList()
                currentRadioIndex = -1
                refreshRadioList()
                citySpinner.isEnabled = false
                citySpinner.adapter = spinnerAdapter(listOf("All cities"))
                val country = selectedCountry
                if (state != null && country != null) {
                    val iso = countries.firstOrNull { it.name == country }?.isoCode.orEmpty()
                    loadCities(country, state, iso)
                    loadStations(country, state, "")
                } else if (state == null && country != null) {
                    status.text = "CHOOSE A STATE"
                }
            }
        }
        citySpinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onNothingSelected(parent: AdapterView<*>?) = Unit

            override fun onItemSelected(
                parent: AdapterView<*>?,
                view: View?,
                position: Int,
                id: Long
            ) {
                val city = if (position > 0) {
                    parent?.getItemAtPosition(position)?.toString()?.takeIf { it in cities }
                } else {
                    null
                }
                if (city == selectedCity) return
                stationRequestGeneration++
                stationTimeout?.let { mainHandler.removeCallbacks(it) }
                stationTimeout = null
                radioRetryAction = null
                cityRetryButton.visibility = View.GONE
                stopPlayback()
                selectedCity = city
                stations = emptyList()
                currentRadioIndex = -1
                refreshRadioList()
                val country = selectedCountry
                val state = selectedState
                if (country != null && state != null) {
                    loadStations(country, state, city.orEmpty())
                }
            }
        }
    }

    private fun spinnerAdapter(entries: List<String>) =
        themedAdapter(entries, android.R.layout.simple_spinner_item).apply {
            setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item)
        }

    private fun themedAdapter(entries: List<String>, layout: Int) =
        object : ArrayAdapter<String>(this, layout, entries) {
            override fun getView(position: Int, convertView: View?, parent: android.view.ViewGroup) =
                super.getView(position, convertView, parent).apply {
                    (this as? TextView)?.apply {
                        setTextColor(Color.parseColor(currentTheme.text))
                        textSize = 14f
                        typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
                        setPadding(dp(14), dp(8), dp(14), dp(8))
                        minHeight = dp(48)
                    }
                }

            override fun getDropDownView(
                position: Int,
                convertView: View?,
                parent: android.view.ViewGroup
            ) = super.getDropDownView(position, convertView, parent).apply {
                (this as? TextView)?.apply {
                    setTextColor(Color.parseColor(currentTheme.text))
                    setBackgroundColor(Color.parseColor(currentTheme.panelTop))
                    textSize = 14f
                    setPadding(dp(12), dp(10), dp(12), dp(10))
                    minHeight = dp(48)
                }
            }
        }

    /**
     * Switches between local-library and radio browsing, clearing state owned
     * by the previous mode before starting any new directory lookup.
     */
    private fun setRadioMode(enabled: Boolean) {
        stopPlayback()
        countryRequestGeneration++
        stateRequestGeneration++
        cityRequestGeneration++
        stationRequestGeneration++
        countryTimeout?.let { mainHandler.removeCallbacks(it) }
        stateTimeout?.let { mainHandler.removeCallbacks(it) }
        cityTimeout?.let { mainHandler.removeCallbacks(it) }
        stationTimeout?.let { mainHandler.removeCallbacks(it) }
        countryTimeout = null
        stateTimeout = null
        stationTimeout = null
        radioRetryAction = null
        cityTimeout = null
        cityRetryButton.visibility = View.GONE
        isRadioMode = enabled
        modeButton.text = if (enabled) "BACK TO LOCAL AUDIO" else "OPEN INTERNET RADIO"
        display.text = if (enabled) "INTERNET RADIO\nREADY" else "TRACK --\n00:00  /  00:00"
        displayCaption.text = if (enabled) "NOW PLAYING  ·  RADIO" else "NOW PLAYING  ·  DISC"
        radioSelectors.visibility = if (enabled) View.VISIBLE else View.GONE
        loadButton.visibility = if (enabled) View.GONE else View.VISIBLE
        repeatButton.visibility = if (enabled) View.GONE else View.VISIBLE
        libraryHeading.text = if (enabled) "RADIO STATIONS" else "YOUR LIBRARY"
        metadata.text = if (enabled) {
            "Choose a country, state, and optional city to browse stations."
        } else {
            "Ready when you are"
        }
        if (enabled) {
            cityRetryButton.visibility = View.GONE
            selectedCountry = null
            selectedState = null
            selectedCity = null
            countries = emptyList()
            states = emptyList()
            cities = emptyList()
            stations = emptyList()
            currentRadioIndex = -1
            refreshRadioList()
            countrySpinner.isEnabled = false
            stateSpinner.isEnabled = false
            citySpinner.isEnabled = false
            countrySpinner.adapter = spinnerAdapter(listOf("Loading countries..."))
            stateSpinner.adapter = spinnerAdapter(listOf("Choose state"))
            citySpinner.adapter = spinnerAdapter(listOf("All cities"))
            status.text = "LOADING COUNTRIES"
            loadCountries()
        } else {
            selectedCountry = null
            selectedState = null
            selectedCity = null
            currentRadioIndex = -1
            display.text = "TRACK --\n00:00  /  00:00"
            displayCaption.text = "NOW PLAYING  ·  DISC"
            refreshLocalList()
            status.text = "READY"
        }
    }

    /**
     * Loads country options off the UI thread and ignores results from stale requests.
     * A main-thread timeout exposes a retry action if the directory does not respond.
     */
    private fun loadCountries() {
        val requestId = ++countryRequestGeneration
        countryTimeout?.let { mainHandler.removeCallbacks(it) }
        radioRetryAction = { loadCountries() }
        cityRetryButton.text = "RETRY COUNTRY SEARCH"
        cityRetryButton.visibility = View.GONE
        countrySpinner.isEnabled = false
        countrySpinner.adapter = spinnerAdapter(listOf("Loading countries..."))
        status.text = "LOADING COUNTRIES"
        val timeout = Runnable {
            if (requestId == countryRequestGeneration && isRadioMode) {
                countryTimeout = null
                countryRequestGeneration++
                countrySpinner.adapter = spinnerAdapter(listOf("Country search timed out"))
                countrySpinner.isEnabled = false
                cityRetryButton.text = "RETRY COUNTRY SEARCH"
                cityRetryButton.visibility = View.VISIBLE
                status.text = "COUNTRY SEARCH TIMED OUT · RETRY"
            }
        }
        countryTimeout = timeout
        mainHandler.postDelayed(timeout, CITY_LOOKUP_TIMEOUT_MS)
        radioWorker.execute {
            try {
                val found = RadioBrowser.countries()
                require(found.isNotEmpty()) { "No countries are available from the radio directory." }
                mainHandler.post {
                    mainHandler.removeCallbacks(timeout)
                    if (countryTimeout === timeout) countryTimeout = null
                    if (requestId != countryRequestGeneration || !isRadioMode) return@post
                    countries = found
                    countrySpinner.adapter = spinnerAdapter(
                        listOf("Choose country") + found.map {
                            "${it.name}  (${it.stationCount})"
                        }
                    )
                    countrySpinner.isEnabled = true
                    citySpinner.isEnabled = false
                    radioRetryAction = null
                    cityRetryButton.visibility = View.GONE
                    status.text = "CHOOSE A COUNTRY"
                }
            } catch (error: Exception) {
                mainHandler.post {
                    mainHandler.removeCallbacks(timeout)
                    if (countryTimeout === timeout) countryTimeout = null
                    if (requestId == countryRequestGeneration && isRadioMode) {
                        countryRequestGeneration++
                        countrySpinner.adapter = spinnerAdapter(listOf("Country search failed"))
                        countrySpinner.isEnabled = false
                        cityRetryButton.text = "RETRY COUNTRY SEARCH"
                        cityRetryButton.visibility = View.VISIBLE
                        status.text = error.message ?: "RADIO DIRECTORY UNAVAILABLE · RETRY"
                    }
                }
            }
        }
    }

    /**
     * Loads distinct states/regions for the selected country without blocking the UI.
     */
    private fun loadStates(country: String) {
        val requestId = ++stateRequestGeneration
        stateTimeout?.let { mainHandler.removeCallbacks(it) }
        radioRetryAction = { loadStates(country) }
        cityRetryButton.text = "RETRY STATE SEARCH"
        countrySpinner.isEnabled = false
        stateSpinner.isEnabled = false
        citySpinner.isEnabled = false
        stateSpinner.adapter = spinnerAdapter(listOf("Loading states..."))
        citySpinner.adapter = spinnerAdapter(listOf("All cities"))
        cityRetryButton.visibility = View.GONE
        status.text = "LOADING STATES"
        val timeout = Runnable {
            if (requestId == stateRequestGeneration && isRadioMode && selectedCountry == country) {
                stateTimeout = null
                stateRequestGeneration++
                countrySpinner.isEnabled = true
                stateSpinner.adapter = spinnerAdapter(listOf("State search timed out"))
                stateSpinner.isEnabled = false
                cityRetryButton.visibility = View.VISIBLE
                status.text = "STATE SEARCH TIMED OUT · RETRY"
            }
        }
        stateTimeout = timeout
        mainHandler.postDelayed(timeout, CITY_LOOKUP_TIMEOUT_MS)
        radioWorker.execute {
            var found: List<String>? = null
            var failure: Exception? = null
            try {
                found = RadioBrowser.states(country)
            } catch (error: Exception) {
                failure = error
            }
            mainHandler.post {
                mainHandler.removeCallbacks(timeout)
                if (stateTimeout === timeout) stateTimeout = null
                if (requestId != stateRequestGeneration || !isRadioMode || selectedCountry != country) {
                    return@post
                }
                countrySpinner.isEnabled = true
                states = found.orEmpty()
                if (failure != null) {
                    stateSpinner.adapter = spinnerAdapter(listOf("State search failed"))
                    stateSpinner.isEnabled = false
                    cityRetryButton.visibility = View.VISIBLE
                    status.text = failure?.message ?: "COULD NOT LOAD STATES"
                } else if (states.isEmpty()) {
                    stateSpinner.adapter = spinnerAdapter(listOf("No states found"))
                    stateSpinner.isEnabled = false
                    cityRetryButton.visibility = View.VISIBLE
                    status.text = "NO STATES FOUND · RETRY OR CHOOSE ANOTHER COUNTRY"
                } else {
                    stateSpinner.adapter = spinnerAdapter(listOf("Choose state") + states)
                    stateSpinner.isEnabled = true
                    radioRetryAction = null
                    status.text = "CHOOSE A STATE"
                }
            }
        }
    }

    /**
     * Loads optional city names for the selected country/state without blocking station browsing.
     */
    private fun loadCities(country: String, state: String, isoCode: String) {
        val requestId = ++cityRequestGeneration
        cityTimeout?.let { mainHandler.removeCallbacks(it) }
        citySpinner.adapter = spinnerAdapter(listOf("All cities"))
        citySpinner.isEnabled = true
        val timeout = Runnable {
            if (requestId == cityRequestGeneration) {
                cityTimeout = null
            }
        }
        cityTimeout = timeout
        mainHandler.postDelayed(timeout, CITY_LOOKUP_TIMEOUT_MS)
        radioWorker.execute {
            val found = RadioBrowser.cities(country, state, isoCode)
            mainHandler.post {
                mainHandler.removeCallbacks(timeout)
                if (cityTimeout === timeout) cityTimeout = null
                if (requestId != cityRequestGeneration || !isRadioMode
                    || selectedCountry != country || selectedState != state) {
                    return@post
                }
                cities = found
                if (cities.isNotEmpty()) {
                    citySpinner.adapter = spinnerAdapter(listOf("All cities") + cities)
                }
                citySpinner.isEnabled = true
            }
        }
    }

    /**
     * Loads playable station URLs for the selected country, state, and optional city.
     * Results are applied only if mode, selection, and request generation still match.
     */
    private fun loadStations(country: String, state: String, city: String) {
        val requestId = ++stationRequestGeneration
        stationTimeout?.let { mainHandler.removeCallbacks(it) }
        radioRetryAction = { loadStations(country, state, city) }
        cityRetryButton.text = "RETRY STATION SEARCH"
        cityRetryButton.visibility = View.GONE
        countrySpinner.isEnabled = false
        stateSpinner.isEnabled = false
        citySpinner.isEnabled = false
        status.text = "SEARCHING STATIONS"
        val expectedCity = city.ifEmpty { null }
        val locationLabel = if (city.isEmpty()) "$state, $country" else "$city, $state, $country"
        val timeout = Runnable {
            if (requestId == stationRequestGeneration && isRadioMode
                && selectedCountry == country && selectedState == state
                && selectedCity == expectedCity) {
                stationTimeout = null
                stationRequestGeneration++
                countrySpinner.isEnabled = true
                stateSpinner.isEnabled = true
                citySpinner.isEnabled = true
                cityRetryButton.visibility = View.VISIBLE
                status.text = "STATION SEARCH TIMED OUT · RETRY"
            }
        }
        stationTimeout = timeout
        mainHandler.postDelayed(timeout, CITY_LOOKUP_TIMEOUT_MS)
        radioWorker.execute {
            var found: List<RadioStation>? = null
            var failure: Exception? = null
            try {
                found = RadioBrowser.stations(country, state, city)
            } catch (error: Exception) {
                failure = error
            }
            mainHandler.post {
                mainHandler.removeCallbacks(timeout)
                if (stationTimeout === timeout) stationTimeout = null
                if (requestId != stationRequestGeneration || !isRadioMode
                    || selectedCountry != country || selectedState != state
                    || selectedCity != expectedCity) {
                    return@post
                }
                countrySpinner.isEnabled = true
                stateSpinner.isEnabled = true
                citySpinner.isEnabled = true
                stations = found.orEmpty()
                if (failure != null || stations.isEmpty()) {
                    radioRetryAction = { loadStations(country, state, city) }
                    cityRetryButton.text = "RETRY STATION SEARCH"
                    cityRetryButton.visibility = View.VISIBLE
                    status.text = failure?.message
                        ?: "NO PLAYABLE STATIONS FOUND FOR ${city.ifEmpty { state }}"
                    refreshRadioList()
                } else {
                    currentRadioIndex = -1
                    refreshRadioList()
                    radioRetryAction = null
                    cityRetryButton.visibility = View.GONE
                    status.text = "${stations.size} STATIONS · USE SKIP TO TUNE"
                    metadata.text = locationLabel
                }
            }
        }
    }

    /** Rebuilds the visible station list and its item count from [stations]. */
    private fun refreshRadioList() {
        itemList.adapter = themedAdapter(
            stations.mapIndexed { index, station ->
                "%02d   %s".format(index + 1, station.name)
            },
            android.R.layout.simple_list_item_1
        )
        libraryCount.text = "${stations.size} STATIONS"
    }

    /** Rebuilds the visible local playlist and its item count from [items]. */
    private fun refreshLocalList() {
        itemList.adapter = themedAdapter(
            items.mapIndexed { index, item ->
                val artist = item.artist.takeIf(String::isNotBlank)?.let { "  ·  $it" } ?: ""
                "%02d   %s%s".format(index + 1, item.title, artist)
            },
            android.R.layout.simple_list_item_1
        )
        libraryCount.text = "${items.size} TRACKS"
    }

    /** Opens the system document picker for one or more audio/image files. */
    private fun openDocumentPicker() {
        val intent = Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type = "*/*"
            putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true)
        }
        startActivityForResult(intent, REQUEST_OPEN_AUDIO)
    }

    @Deprecated("Use the Activity Result API when the Android UI is migrated.")
    /** Converts the picker response into URI inputs for the background importer. */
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

    /**
     * Copies selected document URIs into app storage, extracts image tracks,
     * reads metadata, and publishes the completed playlist on the UI thread.
     *
     * Copying first gives the native path-based importer stable access to files
     * selected through Android's content-provider API.
     *
     * @param uris Document-provider URIs selected by the user.
     */
    private fun importUris(uris: List<Uri>) {
        mainHandler.removeCallbacks(progressUpdater)
        releaseEqualizer()
        spectrumMeter.setActive(false)
        player?.release()
        player = null
        playerPrepared = false
        currentDurationMs = 0
        playingRadio = false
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
                // Copy selected CUE/BIN files into one import root; the native
                // importer can fall back to the referenced BIN basename when
                // the document picker has flattened their original subfolders.
                val copied = uris.map { uri ->
                    val name = queryDisplayName(uri)
                    val destination = File(importDir, name)
                    val input = contentResolver.openInputStream(uri)
                    requireNotNull(input) { "Could not read $name." }.use { source ->
                        destination.outputStream().use { output -> source.copyTo(output) }
                    }
                    destination
                }

                // Extract each image to its own destination to prevent names
                // from separate CUE/ISO imports from colliding.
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
                val audioItems = prepared.map { path -> readAudioMetadata(File(path)) }
                runOnUiThread {
                    player?.release()
                    player = null
                    items.clear()
                    items += audioItems
                    shuffleQueue.clear()
                    if (shuffleEnabled) shuffleQueue += items.indices.shuffled()
                    refreshLocalList()
                    currentIndex = -1
                    playButton.text = "▶"
                    displayCaption.text = "NOW PLAYING  ·  LOCAL FILES"
                    display.text = "LIBRARY READY\n${items.size} TRACKS"
                    metadata.text = "Select a track to view its details."
                    libraryHeading.text = "YOUR LIBRARY"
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

    /** Reads embedded tags when available and falls back to the file name. */
    private fun readAudioMetadata(file: File): AudioItem {
        val fallbackTitle = file.nameWithoutExtension.replace('_', ' ')
        val retriever = MediaMetadataRetriever()
        var title = fallbackTitle
        var artist = ""
        var album = ""
        var bitrate = ""
        try {
            retriever.setDataSource(file.absolutePath)
            title = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE)
                ?.takeIf(String::isNotBlank) ?: fallbackTitle
            artist = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ARTIST)
                ?.takeIf(String::isNotBlank) ?: ""
            album = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ALBUM)
                ?.takeIf(String::isNotBlank) ?: ""
            bitrate = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_BITRATE)
                ?.toIntOrNull()
                ?.takeIf { it > 0 }
                ?.let { "${it / 1000} kbps" } ?: ""
        } catch (error: RuntimeException) {
            Log.w(TAG, "Could not read embedded tags from ${file.name}", error)
        } finally {
            retriever.release()
        }
        return AudioItem(file, title, artist, album, bitrate)
    }

    /** Returns a safe leaf filename for copying a content URI into app storage. */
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

    /** Starts a local playlist row and removes it from the current shuffle cycle. */
    private fun startPlayback(index: Int) {
        if (index !in items.indices) return
        shuffleQueue.remove(index)
        val item = items[index]
        currentIndex = index
        playingRadio = false
        startMedia(item.file.absolutePath, index, item.title, item.detail, item.format, false)
    }

    /** Starts the selected station and updates the track card with directory metadata. */
    private fun playRadioStation(index: Int) {
        if (index !in stations.indices) return
        currentRadioIndex = index
        val station = stations[index]
        val detail = listOf(station.city, station.country, station.tags)
            .filter(String::isNotBlank)
            .joinToString("  ·  ")
        playingRadio = true
        startMedia(
            station.streamUrl,
            index,
            station.name,
            detail,
            "LIVE INTERNET STREAM  ·  ${station.country}",
            true
        )
    }

    /**
     * Replaces the current player with a local file or live stream.
     *
     * All listeners capture the newly created player; preparation is asynchronous,
     * so playback, duration, and the platform equalizer are initialized only after
     * MediaPlayer reports that its audio session is ready.
     *
     * @param source Absolute local path or supported stream URL.
     * @param index Playlist/station row associated with this source.
     * @param title Primary track or station label.
     * @param detail Artist/album or station location/tag details.
     * @param format Format label displayed on the track card.
     * @param isRadio Whether the source is a live stream with no seekable duration.
     */
    private fun startMedia(
        source: String,
        index: Int,
        title: String,
        detail: String,
        format: String,
        isRadio: Boolean
    ) {
        mainHandler.removeCallbacks(progressUpdater)
        releaseEqualizer()
        player?.release()
        playerPrepared = false
        playingRadio = isRadio
        currentDurationMs = 0
        if (!isRadio) currentIndex = index
        playButton.text = "Ⅱ"
        display.text = if (isRadio) "INTERNET RADIO\nCONNECTING..." else {
            "TRACK %02d\nLOADING...".format(index + 1)
        }
        displayCaption.text = if (isRadio) "NOW PLAYING  ·  INTERNET RADIO" else {
            "NOW PLAYING  ·  LOCAL FILES"
        }
        metadata.text = listOf(title, detail).filter(String::isNotBlank).joinToString("\n")
        trackTitle.text = title
        trackDetail.text = detail.ifBlank { if (isRadio) "Internet radio" else "Local audio" }
        trackFormat.text = format
        elapsedLabel.text = "00:00"
        durationLabel.text = if (isRadio) "LIVE" else "00:00"
        trackProgress.progress = 0
        trackProgress.isEnabled = false
        spectrumMeter.setActive(false)
        status.text = if (isRadio) "CONNECTING TO STATION" else "LOADING"

        val newPlayer = MediaPlayer()
        player = newPlayer
        newPlayer.setVolume(volumeLevel, volumeLevel)
        newPlayer.setAudioAttributes(
            AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_MEDIA)
                .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                .build()
        )
        newPlayer.setOnPreparedListener { readyPlayer ->
            playerPrepared = true
            currentDurationMs = if (isRadio) 0 else readyPlayer.duration.coerceAtLeast(0)
            durationLabel.text = if (isRadio) "LIVE" else formatTime(currentDurationMs / 1000)
            trackProgress.isEnabled = !isRadio && currentDurationMs > 0
            // The audio session ID is valid here, so the platform EQ can attach
            // to this player rather than an old or not-yet-prepared session.
            val eqAvailable = configureEqualizer()
            readyPlayer.start()
            status.text = when {
                !eqAvailable -> "PLAYING · EQ UNAVAILABLE"
                isRadio -> "ON AIR"
                else -> "PLAYING"
            }
            spectrumMeter.setActive(true)
            display.text = if (isRadio) "INTERNET RADIO\nON AIR" else {
                displayText(0, currentDurationMs)
            }
            if (!isRadio) mainHandler.post(progressUpdater)
        }
        // Completion advances according to the same repeat/shuffle policy as
        // the manual transport buttons; radio completion tunes the next station.
        newPlayer.setOnCompletionListener {
            if (isRadio) {
                skipRadio(1)
            } else if (shuffleEnabled && shuffleQueue.isNotEmpty()) {
                startPlayback(shuffleQueue.removeAt(0))
            } else if (!shuffleEnabled && currentIndex + 1 < items.size) {
                startPlayback(currentIndex + 1)
            } else if (repeatAll && items.isNotEmpty()) {
                if (shuffleEnabled) {
                    shuffleQueue.clear()
                    shuffleQueue += items.indices.filter { it != currentIndex }.shuffled()
                    startPlayback(if (shuffleQueue.isEmpty()) currentIndex else shuffleQueue.removeAt(0))
                } else {
                    startPlayback(0)
                }
            } else {
                stopPlayback()
                status.text = "DISC FINISHED"
            }
        }
        newPlayer.setOnErrorListener { _, _, _ ->
            playerPrepared = false
            releaseEqualizer()
            spectrumMeter.setActive(false)
            newPlayer.release()
            player = null
            status.text = if (isRadio) "STREAM FAILED · TRY NEXT" else "UNSUPPORTED OR DAMAGED AUDIO"
            playButton.text = "▶"
            true
        }
        try {
            newPlayer.setDataSource(source)
            newPlayer.prepareAsync()
        } catch (error: Exception) {
            releaseEqualizer()
            spectrumMeter.setActive(false)
            newPlayer.release()
            player = null
            playerPrepared = false
            status.text = error.message ?: "COULD NOT PLAY SOURCE"
            playButton.text = "▶"
        }
    }

    /** Pauses, resumes, or initializes the selected local track/radio station. */
    private fun togglePlayback() {
        val activePlayer = player
        if (activePlayer?.isPlaying == true) {
            activePlayer.pause()
            playButton.text = "▶"
            spectrumMeter.setActive(false)
            status.text = "PAUSED"
            mainHandler.removeCallbacks(progressUpdater)
        } else if (activePlayer != null && !playerPrepared) {
            status.text = "LOADING"
        } else if (activePlayer != null && playerPrepared) {
            activePlayer.start()
            playButton.text = "Ⅱ"
            spectrumMeter.setActive(true)
            status.text = if (playingRadio) "ON AIR" else "PLAYING"
            if (!playingRadio) mainHandler.post(progressUpdater)
        } else if (isRadioMode) {
            if (currentRadioIndex >= 0) playRadioStation(currentRadioIndex)
            else status.text = "CHOOSE A CITY, THEN SKIP TO A STATION"
        } else if (items.isNotEmpty()) {
            startPlayback(if (currentIndex >= 0) currentIndex else 0)
        }
    }

    /** Releases playback/effects and resets seek, timing, and track-card state. */
    private fun stopPlayback() {
        mainHandler.removeCallbacks(progressUpdater)
        releaseEqualizer()
        player?.release()
        player = null
        playerPrepared = false
        playingRadio = false
        currentIndex = -1
        currentDurationMs = 0
        playButton.text = "▶"
        spectrumMeter.setActive(false)
        trackProgress.progress = 0
        trackProgress.isEnabled = false
        elapsedLabel.text = "00:00"
        durationLabel.text = "00:00"
        trackTitle.text = "Nothing playing"
        trackDetail.text = selectedCity?.let { "$it, ${selectedCountry.orEmpty()}" }
            ?: "Select a track or station"
        trackFormat.text = "DIGITAL AUDIO"
        display.text = if (isRadioMode) "INTERNET RADIO\nREADY" else "TRACK --\n00:00  /  00:00"
        displayCaption.text = if (isRadioMode) "NOW PLAYING  ·  RADIO" else "NOW PLAYING  ·  DISC"
        if (::metadata.isInitialized) {
            metadata.text = if (isRadioMode) {
                selectedCity?.let { "$it, ${selectedCountry.orEmpty()}" } ?: "Choose a city."
            } else {
                "NO TRACK SELECTED"
            }
        }
        if (::status.isInitialized) status.text = "STOPPED"
    }

    /** Moves to the prior local row or wraps backward through radio stations. */
    private fun previousTrack() {
        if (isRadioMode) {
            skipRadio(-1)
            return
        }
        if (items.isEmpty()) return
        val previous = when {
            currentIndex < 0 -> 0
            currentIndex == 0 -> items.lastIndex
            else -> currentIndex - 1
        }
        startPlayback(previous)
    }

    /** Moves to the next local row or radio station, honoring shuffle mode. */
    private fun nextTrack() {
        if (isRadioMode) {
            skipRadio(1)
            return
        }
        if (items.isEmpty()) return
        val next = if (shuffleEnabled) {
            nextShuffledIndex(items.size, currentIndex)
        } else {
            if (currentIndex < 0 || currentIndex == items.lastIndex) 0 else currentIndex + 1
        }
        startPlayback(next)
    }

    /**
     * Tunes another station, wrapping at either end of the current result list.
     * @param direction Negative selects backward; positive selects forward.
     */
    private fun skipRadio(direction: Int) {
        if (stations.isEmpty()) {
            status.text = "CHOOSE A COUNTRY AND CITY FIRST"
            return
        }
        val next = if (shuffleEnabled && direction > 0 && stations.size > 1) {
            randomOtherIndex(stations.size, currentRadioIndex)
        } else if (currentRadioIndex < 0) {
            if (direction < 0) stations.lastIndex else 0
        } else {
            (currentRadioIndex + direction + stations.size) % stations.size
        }
        playRadioStation(next)
    }

    /**
     * Draws the next entry from a shuffled cycle, excluding the current row on refill.
     * @return Playlist row to start.
     */
    private fun nextShuffledIndex(count: Int, current: Int): Int {
        if (count <= 1) return current.coerceAtLeast(0)
        if (shuffleQueue.none { it in 0 until count }) {
            shuffleQueue.clear()
            shuffleQueue += (0 until count).filter { it != current }.shuffled()
        }
        return shuffleQueue.removeAt(0)
    }

    /** Chooses a random valid row other than the current one when possible. */
    private fun randomOtherIndex(count: Int, current: Int): Int {
        if (count <= 1) return current.coerceAtLeast(0)
        if (current !in 0 until count) return Random.nextInt(count)
        val candidate = Random.nextInt(count - 1)
        return if (candidate >= current) candidate + 1 else candidate
    }

    /** Formats the LCD's track number, elapsed time, and non-negative remaining time. */
    private fun displayText(positionMs: Int, durationMs: Int): String {
        val elapsed = formatTime(positionMs / 1000)
        val remaining = formatTime(((durationMs - positionMs).coerceAtLeast(0)) / 1000)
        return "TRACK %02d\n%s  /  %s".format(
            (currentIndex + 1).coerceAtLeast(0),
            elapsed,
            remaining
        )
    }

    /** Formats whole seconds as a zero-padded MM:SS label. */
    private fun formatTime(seconds: Int): String =
        "%02d:%02d".format(seconds / 60, seconds % 60)

    /** Converts a density-independent dimension to the current display's pixels. */
    private fun dp(value: Int): Int = (value * resources.displayMetrics.density).toInt()

    companion object {
        private const val REQUEST_OPEN_AUDIO = 4
        private const val CITY_LOOKUP_TIMEOUT_MS = 18_000L
        private const val TAG = "NovaCDPlayer"

        init {
            System.loadLibrary("audio_import")
        }
    }
}
