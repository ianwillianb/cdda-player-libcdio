package org.cddaplayer.app

import org.json.JSONArray
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.nio.charset.StandardCharsets
import android.os.SystemClock

/** A radio-directory country and its reported count of available stations. */
internal data class RadioCountry(val name: String, val stationCount: Int)

/** A playable directory result with the labels needed by the receiver UI. */
internal data class RadioStation(
    val name: String,
    val streamUrl: String,
    val country: String,
    val city: String,
    val tags: String
)

/**
 * Synchronous client for the Radio Browser JSON API.
 *
 * Call network methods from a worker thread. Requests use a bounded overall
 * deadline and try alternate directory mirrors before reporting failure.
 */
internal object RadioBrowser {
    private val apiHosts = listOf("de1", "nl1", "at1")

    /** Returns countries with at least one station, ordered by directory count. */
    fun countries(): List<RadioCountry> =
        get("countries?hidebroken=true&order=stationcount&reverse=true")
            .asSequence()
            .map {
                RadioCountry(
                    name = it.optString("name"),
                    stationCount = it.optInt("stationcount")
                )
            }
            .filter { it.name.isNotBlank() && it.stationCount > 0 }
            .toList()

    /**
     * Finds distinct nonblank city names for a country.
     * @param country Directory country name used to filter station results.
     */
    fun cities(country: String): List<String> {
        return normalizeCities(
            get(
                "stations/search?country=${encode(country)}&hidebroken=true" +
                    "&order=clickcount&reverse=true&limit=2500"
            ).map { it.optString("city").trim() }
        )
    }

    /** Removes blank/duplicate city labels and sorts the remainder for the picker. */
    private fun normalizeCities(values: List<String>): List<String> =
        values.asSequence()
            .filter(String::isNotBlank)
            .distinctBy { it.lowercase() }
            .sortedWith(String.CASE_INSENSITIVE_ORDER)
            .toList()

    /**
     * Returns HTTP(S) stations for the requested country and city.
     * @param country Selected country label.
     * @param city Selected city label.
     */
    fun stations(country: String, city: String): List<RadioStation> =
        get(
            "stations/search?country=${encode(country)}&city=${encode(city)}" +
                "&hidebroken=true&order=votes&reverse=true&limit=100"
        )
            .asSequence()
            .map {
                RadioStation(
                    name = it.optString("name").ifBlank { "Unnamed station" },
                    streamUrl = it.optString("url_resolved").ifBlank {
                        it.optString("url")
                    },
                    country = it.optString("country").ifBlank { country },
                    city = city,
                    tags = it.optString("tags")
                )
            }
            .filter { it.streamUrl.startsWith("https://") || it.streamUrl.startsWith("http://") }
            .toList()

    /**
     * Fetches one JSON-array endpoint, trying each configured mirror in order.
     *
     * The deadline is shared across mirrors rather than restarted for every
     * connection, bounding the total time that a caller waits for directory data.
     *
     * @param path Endpoint path and query relative to the mirror's `/json/` root.
     * @return The array's objects in response order.
     * @throws IOException If no mirror returns a successful, readable response.
     */
    private fun get(path: String): List<org.json.JSONObject> {
        var lastError: IOException? = null
        val deadline = SystemClock.elapsedRealtime() + 15_000L
        for (host in apiHosts) {
            val remainingMs = deadline - SystemClock.elapsedRealtime()
            if (remainingMs <= 0) break
            val connection = URL("https://$host.api.radio-browser.info/json/$path")
                .openConnection() as HttpURLConnection
            connection.requestMethod = "GET"
            connection.connectTimeout = minOf(3_000L, remainingMs).toInt()
            connection.readTimeout = minOf(5_000L, remainingMs).toInt()
            connection.setRequestProperty("User-Agent", "NovaCDPlayer/1.0")
            try {
                val status = connection.responseCode
                if (status !in 200..299) {
                    throw IOException("Radio directory returned HTTP $status.")
                }
                val response = connection.inputStream.bufferedReader().use { it.readText() }
                val array = JSONArray(response)
                return (0 until array.length()).map { array.getJSONObject(it) }
            } catch (error: IOException) {
                lastError = error
            } finally {
                // Always release the socket before trying another mirror.
                connection.disconnect()
            }
        }
        throw IOException("Radio directory timed out or is unavailable. Check your connection.", lastError)
    }

    /** Encodes a user-selected label as a UTF-8 URL query value. */
    private fun encode(value: String): String =
        URLEncoder.encode(value, StandardCharsets.UTF_8.name())
}
