package org.cddaplayer.app

import android.content.res.AssetManager
import org.json.JSONArray

/**
 * One complete visual palette for the receiver interface.
 *
 * Colors are stored as Android-compatible color strings so the same bundled
 * theme catalog can be read by the Android and Linux front ends.
 *
 * @property id Stable preference key used to restore the selected palette.
 * @property name Human-readable label shown in the theme picker.
 * @property panelTop Upper receiver-panel gradient color.
 * @property panelBottom Lower receiver-panel gradient color.
 * @property lcdTop Upper LCD-glass gradient color.
 * @property lcdBottom Lower LCD-glass gradient color.
 * @property lcdText Text and indicators rendered inside the LCD.
 * @property buttonTop Upper control-button gradient color.
 * @property buttonBottom Lower control-button gradient color.
 * @property text Default text color for controls and labels.
 * @property accent Highlight color used for selected controls and disc artwork.
 * @property border Outline color used around panels and controls.
 */
internal data class PlayerTheme(
    val id: String,
    val name: String,
    val panelTop: String,
    val panelBottom: String,
    val lcdTop: String,
    val lcdBottom: String,
    val lcdText: String,
    val buttonTop: String,
    val buttonBottom: String,
    val text: String,
    val accent: String,
    val border: String
)

/** Loads and validates the app's bundled receiver color palettes. */
internal object ThemeCatalog {
    /**
     * Reads each theme from the packaged `themes.json` asset.
     *
     * Required keys are read with `getString`, so malformed or incomplete
     * catalog entries fail immediately instead of silently creating partial themes.
     *
     * @param assets Android asset manager that owns `themes.json`.
     * @return Themes in catalog order; the caller chooses the default and selection.
     * @throws org.json.JSONException If the catalog is invalid or a required key is absent.
     */
    fun load(assets: AssetManager): List<PlayerTheme> {
        val json = assets.open("themes.json").bufferedReader().use { it.readText() }
        val entries = JSONArray(json)
        return (0 until entries.length()).map { index ->
            val theme = entries.getJSONObject(index)
            PlayerTheme(
                id = theme.getString("id"),
                name = theme.getString("name"),
                panelTop = theme.getString("panelTop"),
                panelBottom = theme.getString("panelBottom"),
                lcdTop = theme.getString("lcdTop"),
                lcdBottom = theme.getString("lcdBottom"),
                lcdText = theme.getString("lcdText"),
                buttonTop = theme.getString("buttonTop"),
                buttonBottom = theme.getString("buttonBottom"),
                text = theme.getString("text"),
                accent = theme.getString("accent"),
                border = theme.getString("border")
            )
        }
    }
}
