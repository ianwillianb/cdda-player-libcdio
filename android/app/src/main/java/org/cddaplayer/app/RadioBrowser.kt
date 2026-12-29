package org.cddaplayer.app

import org.json.JSONArray
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.nio.charset.StandardCharsets

internal data class RadioCountry(val name: String, val stationCount: Int)

internal data class RadioStation(
    val name: String,
    val streamUrl: String,
    val country: String,
    val city: String,
    val tags: String
)

internal object RadioBrowser {
    private val apiHosts = listOf("de1", "nl1", "at1")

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

    fun cities(country: String): List<String> {
        val directoryCities = try {
            get("cities?country=${encode(country)}&hidebroken=true&order=stationcount&reverse=true")
                .map { it.optString("name").trim() }
        } catch (_: IOException) {
            emptyList()
        }
        if (directoryCities.isNotEmpty()) return normalizeCities(directoryCities)

        return normalizeCities(
            get(
                "stations/search?country=${encode(country)}&hidebroken=true" +
                    "&order=clickcount&reverse=true&limit=10000"
            ).map { it.optString("city").trim() }
        )
    }

    private fun normalizeCities(values: List<String>): List<String> =
        values.asSequence()
            .filter(String::isNotBlank)
            .distinctBy { it.lowercase() }
            .sortedWith(String.CASE_INSENSITIVE_ORDER)
            .toList()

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

    private fun get(path: String): List<org.json.JSONObject> {
        var lastError: IOException? = null
        for (host in apiHosts) {
            val connection = URL("https://$host.api.radio-browser.info/json/$path")
                .openConnection() as HttpURLConnection
            connection.requestMethod = "GET"
            connection.connectTimeout = 8_000
            connection.readTimeout = 12_000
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
        throw IOException("The radio directory is unavailable. Check your connection.", lastError)
    }

    private fun encode(value: String): String =
        URLEncoder.encode(value, StandardCharsets.UTF_8.name())
}
