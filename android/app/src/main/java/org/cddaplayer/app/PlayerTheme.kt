package org.cddaplayer.app

import android.content.res.AssetManager
import org.json.JSONArray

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

internal object ThemeCatalog {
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
