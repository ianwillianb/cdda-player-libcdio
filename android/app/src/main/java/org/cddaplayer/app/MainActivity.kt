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
import android.widget.Spinner
import android.widget.TextView
import java.io.File
import java.util.concurrent.Executors

class MainActivity : Activity() {
    private data class AudioItem(
        val file: File,
        val title: String,
        val artist: String,
        val album: String
    ) {
        val detail: String
            get() = listOf(artist, album).filter(String::isNotBlank).joinToString("  ·  ")
    }

    private val importer = Executors.newSingleThreadExecutor()
    private val radioWorker = Executors.newSingleThreadExecutor()
    private val mainHandler = Handler(Looper.getMainLooper())
    private val items = mutableListOf<AudioItem>()
    private val themedButtons = mutableListOf<Button>()
    private val themedLabels = mutableListOf<TextView>()
    private var countries = emptyList<RadioCountry>()
    private var cities = emptyList<String>()
    private var stations = emptyList<RadioStation>()
    private var selectedCountry: String? = null
    private var selectedCity: String? = null
    private var currentRadioIndex = -1
    private var isRadioMode = false
    private var playingRadio = false
    private lateinit var themes: List<PlayerTheme>
    private lateinit var currentTheme: PlayerTheme
    private lateinit var preferences: SharedPreferences
    private var player: MediaPlayer? = null
    private var playerPrepared = false
    private var currentIndex = -1
    private var repeatAll = false

    private lateinit var display: TextView
    private lateinit var metadata: TextView
    private lateinit var status: TextView
    private lateinit var itemList: ListView
    private lateinit var playButton: Button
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
    private lateinit var radioSelectors: LinearLayout
    private lateinit var countrySpinner: Spinner
    private lateinit var citySpinner: Spinner

    private val progressUpdater = object : Runnable {
        override fun run() {
            val activePlayer = player
            if (activePlayer != null && activePlayer.isPlaying) {
                if (!playingRadio) {
                    display.text = displayText(activePlayer.currentPosition, activePlayer.duration)
                }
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
        themes = ThemeCatalog.load(assets)
        preferences = getSharedPreferences("player-appearance", MODE_PRIVATE)
        val savedTheme = preferences.getString("theme", "silver")
        currentTheme = themes.firstOrNull { it.id == savedTheme } ?: themes.first()
        createInterface()
        applyTheme(currentTheme, save = false)
    }

    override fun onDestroy() {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        player = null
        importer.shutdownNow()
        radioWorker.shutdownNow()
        super.onDestroy()
    }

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
        displayCard.addView(display)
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
            LinearLayout.LayoutParams(0, dp(64), 1f).apply { marginEnd = dp(6) })
        radioSelectors.addView(radioField("CITY", citySpinner),
            LinearLayout.LayoutParams(0, dp(64), 1f).apply { marginStart = dp(6) })
        panel.addView(radioSelectors, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(64)
        ).apply { topMargin = dp(12) })
        configureRadioSpinners()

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

        val controls = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        controls.addView(makeButton("PREV").apply {
            textSize = 9f
            setOnClickListener { previousTrack() }
        }, controlParams())
        playButton = makeButton("▶").apply {
            textSize = 19f
            setOnClickListener { togglePlayback() }
        }
        controls.addView(playButton, controlParams(1.2f))
        controls.addView(makeButton("STOP").apply {
            textSize = 9f
            setOnClickListener { stopPlayback() }
        }, controlParams())
        controls.addView(makeButton("NEXT").apply {
            textSize = 9f
            setOnClickListener { nextTrack() }
        }, controlParams())
        panel.addView(controls, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(54)
        ).apply { topMargin = dp(10) })

        val footer = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            orientation = LinearLayout.HORIZONTAL
        }
        repeatButton = makeButton("REPEAT ALL").apply {
            textSize = 9f
            minHeight = dp(36)
        }
        repeatButton.setOnClickListener {
            repeatAll = !repeatAll
            repeatButton.alpha = if (repeatAll) 1f else 0.78f
            status.text = if (repeatAll) "REPEAT ALL ENABLED" else "READY"
        }
        footer.addView(repeatButton, LinearLayout.LayoutParams(dp(116), dp(36)))
        status = TextView(this).apply {
            text = "READY"
            textSize = 9f
            letterSpacing = 0.1f
            gravity = Gravity.CENTER_VERTICAL or Gravity.END
            setTextColor(Color.parseColor(currentTheme.text))
            maxLines = 1
            ellipsize = android.text.TextUtils.TruncateAt.END
        }
        footer.addView(status, LinearLayout.LayoutParams(0, dp(36), 1f).apply {
            marginStart = dp(8)
        })
        panel.addView(footer, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, dp(36)
        ).apply { topMargin = dp(8) })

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

    private fun panelBackground(theme: PlayerTheme) = GradientDrawable().apply {
        setColor(mixColor(Color.parseColor(theme.panelTop), Color.parseColor(theme.panelBottom), 0.16f))
        setStroke(dp(1), Color.parseColor(theme.border))
    }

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

    private fun listBackground(theme: PlayerTheme) = GradientDrawable().apply {
        cornerRadius = dp(10).toFloat()
        setColor(mixColor(Color.parseColor(theme.panelTop), Color.parseColor(theme.panelBottom), 0.24f))
        setStroke(dp(1), Color.parseColor(theme.border))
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
            minHeight = dp(42)
            background = buttonBackground(currentTheme)
            stateListAnimator = null
            elevation = 0f
        }
        themedButtons += button
        return button
    }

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

    private fun applyTheme(theme: PlayerTheme, save: Boolean = true) {
        currentTheme = theme
        if (::panel.isInitialized) panel.background = panelBackground(theme)
        if (::displayCard.isInitialized) displayCard.background = lcdBackground(theme)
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
        themedLabels.forEach { it.setTextColor(Color.parseColor(theme.text)) }
        if (::status.isInitialized) status.setTextColor(Color.parseColor(theme.text))
        themedButtons.forEach { button ->
            val primary = button === playButton
            button.background = if (primary) primaryButtonBackground(theme) else buttonBackground(theme)
            button.setTextColor(
                if (primary) contrastingText(Color.parseColor(theme.accent))
                else Color.parseColor(theme.text)
            )
        }
        if (::countrySpinner.isInitialized) {
            countrySpinner.backgroundTintList = android.content.res.ColorStateList.valueOf(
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

    private fun configureRadioSpinners() {
        countrySpinner.adapter = spinnerAdapter(listOf("Choose country"))
        citySpinner.adapter = spinnerAdapter(listOf("Choose city"))
        countrySpinner.onItemSelectedListener = object : AdapterView.OnItemSelectedListener {
            override fun onNothingSelected(parent: AdapterView<*>?) = Unit

            override fun onItemSelected(
                parent: AdapterView<*>?,
                view: View?,
                position: Int,
                id: Long
            ) {
                val country = countries.getOrNull(position - 1)?.name
                if (country == selectedCountry) return
                stopPlayback()
                selectedCountry = country
                selectedCity = null
                cities = emptyList()
                stations = emptyList()
                currentRadioIndex = -1
                refreshRadioList()
                citySpinner.isEnabled = false
                citySpinner.adapter = spinnerAdapter(listOf("Choose city"))
                status.text = if (country == null) "CHOOSE A COUNTRY" else "LOADING CITIES"
                if (country != null) loadCities(country)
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
                stopPlayback()
                selectedCity = city
                stations = emptyList()
                currentRadioIndex = -1
                refreshRadioList()
                if (city != null && selectedCountry != null) {
                    loadStations(selectedCountry!!, city)
                } else if (city == null && selectedCountry != null) {
                    status.text = "CHOOSE A CITY"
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

    private fun setRadioMode(enabled: Boolean) {
        stopPlayback()
        isRadioMode = enabled
        modeButton.text = if (enabled) "BACK TO LOCAL AUDIO" else "OPEN INTERNET RADIO"
        display.text = if (enabled) "INTERNET RADIO\nREADY" else "TRACK --\n00:00  /  00:00"
        displayCaption.text = if (enabled) "NOW PLAYING  ·  RADIO" else "NOW PLAYING  ·  DISC"
        radioSelectors.visibility = if (enabled) View.VISIBLE else View.GONE
        loadButton.visibility = if (enabled) View.GONE else View.VISIBLE
        repeatButton.visibility = if (enabled) View.GONE else View.VISIBLE
        libraryHeading.text = if (enabled) "CITY STATIONS" else "YOUR LIBRARY"
        metadata.text = if (enabled) {
            "Choose a country and city to browse stations."
        } else {
            "Ready when you are"
        }
        if (enabled) {
            selectedCountry = null
            selectedCity = null
            countries = emptyList()
            cities = emptyList()
            stations = emptyList()
            currentRadioIndex = -1
            refreshRadioList()
            countrySpinner.isEnabled = false
            citySpinner.isEnabled = false
            countrySpinner.adapter = spinnerAdapter(listOf("Loading countries..."))
            citySpinner.adapter = spinnerAdapter(listOf("Choose city"))
            status.text = "LOADING COUNTRIES"
            loadCountries()
        } else {
            selectedCountry = null
            selectedCity = null
            currentRadioIndex = -1
            display.text = "TRACK --\n00:00  /  00:00"
            displayCaption.text = "NOW PLAYING  ·  DISC"
            refreshLocalList()
            status.text = "READY"
        }
    }

    private fun loadCountries() {
        radioWorker.execute {
            try {
                val found = RadioBrowser.countries()
                require(found.isNotEmpty()) { "No countries are available from the radio directory." }
                runOnUiThread {
                    if (!isRadioMode) return@runOnUiThread
                    countries = found
                    countrySpinner.adapter = spinnerAdapter(
                        listOf("Choose country") + found.map {
                            "${it.name}  (${it.stationCount})"
                        }
                    )
                    countrySpinner.isEnabled = true
                    citySpinner.isEnabled = false
                    status.text = "CHOOSE A COUNTRY"
                }
            } catch (error: Exception) {
                runOnUiThread {
                    if (isRadioMode) {
                        countrySpinner.isEnabled = true
                        status.text = error.message ?: "RADIO DIRECTORY UNAVAILABLE"
                    }
                }
            }
        }
    }

    private fun loadCities(country: String) {
        countrySpinner.isEnabled = false
        citySpinner.isEnabled = false
        citySpinner.adapter = spinnerAdapter(listOf("Loading cities..."))
        status.text = "LOADING CITIES"
        radioWorker.execute {
            try {
                val found = RadioBrowser.cities(country)
                require(found.isNotEmpty()) { "No cities with stations were found for $country." }
                runOnUiThread {
                    if (!isRadioMode || selectedCountry != country) return@runOnUiThread
                    cities = found
                    citySpinner.adapter = spinnerAdapter(listOf("Choose city") + found)
                    citySpinner.isEnabled = true
                    countrySpinner.isEnabled = true
                    status.text = "CHOOSE A CITY"
                }
            } catch (error: Exception) {
                runOnUiThread {
                    if (selectedCountry == country) {
                        countrySpinner.isEnabled = true
                        status.text = error.message ?: "COULD NOT LOAD CITIES"
                    }
                }
            }
        }
    }

    private fun loadStations(country: String, city: String) {
        countrySpinner.isEnabled = false
        citySpinner.isEnabled = false
        status.text = "SEARCHING STATIONS"
        radioWorker.execute {
            try {
                val found = RadioBrowser.stations(country, city)
                require(found.isNotEmpty()) { "No playable stations were found for $city." }
                runOnUiThread {
                    if (!isRadioMode || selectedCountry != country || selectedCity != city) {
                        return@runOnUiThread
                    }
                    stations = found
                    currentRadioIndex = -1
                    refreshRadioList()
                    countrySpinner.isEnabled = true
                    citySpinner.isEnabled = true
                    status.text = "${found.size} STATIONS · USE SKIP TO TUNE"
                    metadata.text = "$city, $country"
                }
            } catch (error: Exception) {
                runOnUiThread {
                    if (selectedCountry == country && selectedCity == city) {
                        countrySpinner.isEnabled = true
                        citySpinner.isEnabled = true
                        status.text = error.message ?: "STATION SEARCH FAILED"
                    }
                }
            }
        }
    }

    private fun refreshRadioList() {
        itemList.adapter = themedAdapter(
            stations.mapIndexed { index, station ->
                "%02d   %s".format(index + 1, station.name)
            },
            android.R.layout.simple_list_item_1
        )
        libraryCount.text = "${stations.size} STATIONS"
    }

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
                val audioItems = prepared.map { path -> readAudioMetadata(File(path)) }
                runOnUiThread {
                    player?.release()
                    player = null
                    items.clear()
                    items += audioItems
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

    private fun readAudioMetadata(file: File): AudioItem {
        val fallbackTitle = file.nameWithoutExtension.replace('_', ' ')
        val retriever = MediaMetadataRetriever()
        var title = fallbackTitle
        var artist = ""
        var album = ""
        try {
            retriever.setDataSource(file.absolutePath)
            title = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_TITLE)
                ?.takeIf(String::isNotBlank) ?: fallbackTitle
            artist = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ARTIST)
                ?.takeIf(String::isNotBlank) ?: ""
            album = retriever.extractMetadata(MediaMetadataRetriever.METADATA_KEY_ALBUM)
                ?.takeIf(String::isNotBlank) ?: ""
        } catch (error: RuntimeException) {
            Log.w(TAG, "Could not read embedded tags from ${file.name}", error)
        } finally {
            retriever.release()
        }
        return AudioItem(file, title, artist, album)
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
        val item = items[index]
        currentIndex = index
        playingRadio = false
        startMedia(item.file.absolutePath, index, item.title, item.detail, false)
    }

    private fun playRadioStation(index: Int) {
        if (index !in stations.indices) return
        currentRadioIndex = index
        val station = stations[index]
        val detail = listOf(station.city, station.country, station.tags)
            .filter(String::isNotBlank)
            .joinToString("  ·  ")
        playingRadio = true
        startMedia(station.streamUrl, index, station.name, detail, true)
    }

    private fun startMedia(
        source: String,
        index: Int,
        title: String,
        detail: String,
        isRadio: Boolean
    ) {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        playerPrepared = false
        playingRadio = isRadio
        if (!isRadio) currentIndex = index
        playButton.text = "Ⅱ"
        display.text = if (isRadio) "INTERNET RADIO\nCONNECTING..." else {
            "TRACK %02d\nLOADING...".format(index + 1)
        }
        displayCaption.text = if (isRadio) "NOW PLAYING  ·  INTERNET RADIO" else {
            "NOW PLAYING  ·  LOCAL FILES"
        }
        metadata.text = listOf(title, detail).filter(String::isNotBlank).joinToString("\n")
        status.text = if (isRadio) "CONNECTING TO STATION" else "LOADING"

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
            status.text = if (isRadio) "ON AIR" else "PLAYING"
            display.text = if (isRadio) "INTERNET RADIO\nON AIR" else {
                displayText(0, readyPlayer.duration)
            }
            mainHandler.post(progressUpdater)
        }
        newPlayer.setOnCompletionListener {
            if (isRadio) {
                skipRadio(1)
            } else if (currentIndex + 1 < items.size) {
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
            status.text = if (isRadio) "STREAM FAILED · TRY NEXT" else "UNSUPPORTED OR DAMAGED AUDIO"
            playButton.text = "▶"
            true
        }
        try {
            newPlayer.setDataSource(source)
            newPlayer.prepareAsync()
        } catch (error: Exception) {
            newPlayer.release()
            player = null
            playerPrepared = false
            status.text = error.message ?: "COULD NOT PLAY SOURCE"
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
        } else if (activePlayer != null && playerPrepared) {
            activePlayer.start()
            playButton.text = "Ⅱ"
            status.text = if (playingRadio) "ON AIR" else "PLAYING"
            mainHandler.post(progressUpdater)
        } else if (isRadioMode) {
            if (currentRadioIndex >= 0) playRadioStation(currentRadioIndex)
            else status.text = "CHOOSE A CITY, THEN SKIP TO A STATION"
        } else if (items.isNotEmpty()) {
            startPlayback(if (currentIndex >= 0) currentIndex else 0)
        }
    }

    private fun stopPlayback() {
        mainHandler.removeCallbacks(progressUpdater)
        player?.release()
        player = null
        playerPrepared = false
        playingRadio = false
        currentIndex = -1
        playButton.text = "▶"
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

    private fun nextTrack() {
        if (isRadioMode) {
            skipRadio(1)
            return
        }
        if (items.isEmpty()) return
        startPlayback(if (currentIndex < 0 || currentIndex == items.lastIndex) 0 else currentIndex + 1)
    }

    private fun skipRadio(direction: Int) {
        if (stations.isEmpty()) {
            status.text = "CHOOSE A COUNTRY AND CITY FIRST"
            return
        }
        val next = if (currentRadioIndex < 0) {
            if (direction < 0) stations.lastIndex else 0
        } else {
            (currentRadioIndex + direction + stations.size) % stations.size
        }
        playRadioStation(next)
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
        private const val TAG = "NovaCDPlayer"

        init {
            System.loadLibrary("audio_import")
        }
    }
}
