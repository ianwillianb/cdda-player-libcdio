package org.cddaplayer.app

import android.os.SystemClock
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

/** A radio-directory country, its ISO 3166-1 alpha-2 code, and station count. */
internal data class RadioCountry(
    val name: String,
    val isoCode: String,
    val stationCount: Int
)

/** A playable directory result with the labels needed by the receiver UI. */
internal data class RadioStation(
    val name: String,
    val streamUrl: String,
    val country: String,
    val city: String,
    val tags: String
)

/**
 * Synchronous client for the Radio Browser JSON API (and optional CountriesNow
 * city lookups).
 *
 * Call network methods from a worker thread. Requests use a bounded overall
 * deadline and try alternate directory mirrors before reporting failure.
 */
internal object RadioBrowser {
    private val apiHosts = listOf("de1", "nl1", "at1")
    @Volatile private var countriesNowNames: Map<String, String> = emptyMap()

    /** Returns countries with at least one station, ordered by directory count. */
    fun countries(): List<RadioCountry> =
        get("countries?hidebroken=true&order=stationcount&reverse=true")
            .asSequence()
            .map {
                RadioCountry(
                    name = it.optString("name"),
                    isoCode = it.optString("iso_3166_1").trim().uppercase(),
                    stationCount = it.optInt("stationcount")
                )
            }
            .filter { it.name.isNotBlank() && it.stationCount > 0 }
            .toList()

    /**
     * Finds distinct nonblank state/region names for a country.
     *
     * Radio Browser exposes subdivisions under `/json/states/{country}/`
     * (the trailing slash selects country filtering instead of state-name filtering).
     */
    fun states(country: String): List<String> =
        normalizeLabels(
            get(
                "states/${encodePathSegment(country)}/?hidebroken=true" +
                    "&order=stationcount&reverse=true"
            )
                .filter { it.optInt("stationcount") > 0 }
                .map { it.optString("name").trim() }
        )

    /**
     * Looks up cities for a country/state via CountriesNow, returning an empty
     * list if the directory does not recognize the subdivision or times out.
     */
    fun cities(country: String, state: String, isoCode: String = ""): List<String> {
        val lookupCountry = resolveCountriesNowName(country, isoCode)
        val url = "https://countriesnow.space/api/v0.1/countries/state/cities/q" +
            "?country=${encode(lookupCountry)}&state=${encode(state)}"
        return try {
            val root = getJsonObject(url, timeoutMs = 6_000L)
            if (root.optBoolean("error", true)) return emptyList()
            val array = root.optJSONArray("data") ?: return emptyList()
            normalizeLabels((0 until array.length()).map { array.optString(it).trim() })
        } catch (_: Exception) {
            emptyList()
        }
    }

    /** Removes blank/duplicate labels and sorts the remainder for the picker. */
    private fun normalizeLabels(values: List<String>): List<String> =
        values.asSequence()
            .filter(String::isNotBlank)
            .distinctBy { it.lowercase() }
            .sortedWith(String.CASE_INSENSITIVE_ORDER)
            .toList()

    /**
     * Returns HTTP(S) stations for the requested country, state, and optional city.
     * When a city is supplied and no state-scoped station matches by name, falls
     * back to a country-scoped name search because some entries omit `state`.
     */
    fun stations(country: String, state: String, city: String = ""): List<RadioStation> {
        val stateQuery = "stations/search?country=${encode(country)}&countryExact=true" +
            "&state=${encode(state)}&stateExact=true" +
            (if (city.isNotBlank()) "&name=${encode(city)}" else "") +
            "&hidebroken=true&order=votes&reverse=true&limit=100"
        val primary = parseStations(get(stateQuery), country, city.ifBlank { state })
        if (primary.isNotEmpty() || city.isBlank()) return primary

        val fallbackQuery = "stations/search?country=${encode(country)}&countryExact=true" +
            "&name=${encode(city)}&hidebroken=true&order=votes&reverse=true&limit=100"
        return parseStations(get(fallbackQuery), country, city)
    }

    private fun parseStations(
        objects: List<JSONObject>,
        country: String,
        fallbackLocation: String
    ): List<RadioStation> =
        objects.asSequence()
            .map {
                RadioStation(
                    name = it.optString("name").ifBlank { "Unnamed station" },
                    streamUrl = it.optString("url_resolved").ifBlank {
                        it.optString("url")
                    },
                    country = it.optString("country").ifBlank { country },
                    city = it.optString("state").ifBlank { fallbackLocation },
                    tags = it.optString("tags")
                )
            }
            .filter { it.streamUrl.startsWith("https://") || it.streamUrl.startsWith("http://") }
            .toList()

    private fun resolveCountriesNowName(country: String, isoCode: String): String {
        val iso = isoCode.trim().uppercase()
        if (iso.isEmpty()) return country
        countriesNowNames[iso]?.let { return it }
        if (countriesNowNames.isEmpty()) {
            try {
                val root = getJsonObject(
                    "https://countriesnow.space/api/v0.1/countries/iso",
                    timeoutMs = 5_000L
                )
                val data = root.optJSONArray("data")
                if (data != null) {
                    val map = HashMap<String, String>(data.length())
                    for (i in 0 until data.length()) {
                        val obj = data.optJSONObject(i) ?: continue
                        val code = obj.optString("Iso2").trim().uppercase()
                        val name = obj.optString("name").trim()
                        if (code.isNotEmpty() && name.isNotEmpty()) map[code] = name
                    }
                    countriesNowNames = map
                }
            } catch (_: Exception) {
                // Fall back to the Radio Browser country name.
            }
        }
        return countriesNowNames[iso] ?: country
    }

    private fun getJsonObject(url: String, timeoutMs: Long): JSONObject {
        val connection = URL(url).openConnection() as HttpURLConnection
        connection.requestMethod = "GET"
        connection.connectTimeout = timeoutMs.toInt()
        connection.readTimeout = timeoutMs.toInt()
        connection.setRequestProperty("User-Agent", "NovaCDPlayer/1.0")
        return try {
            val status = connection.responseCode
            if (status !in 200..299) {
                throw IOException("HTTP $status")
            }
            val response = connection.inputStream.bufferedReader().use { it.readText() }
            JSONObject(response)
        } finally {
            connection.disconnect()
        }
    }

    /**
     * Fetches one JSON-array endpoint, trying each configured mirror in order.
     *
     * The deadline is shared across mirrors rather than restarted for every
     * connection, bounding the total time that a caller waits for directory data.
     */
    private fun get(path: String): List<JSONObject> {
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
                connection.disconnect()
            }
        }
        throw IOException("Radio directory timed out or is unavailable. Check your connection.", lastError)
    }

    /** Encodes a user-selected label as a UTF-8 URL query value. */
    private fun encode(value: String): String =
        URLEncoder.encode(value, StandardCharsets.UTF_8.name())

    /** Encodes a URL path segment using `%20` for spaces instead of `+`. */
    private fun encodePathSegment(value: String): String =
        encode(value).replace("+", "%20")
}
