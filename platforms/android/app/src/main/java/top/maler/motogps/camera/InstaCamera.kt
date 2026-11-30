package top.maler.motogps.camera

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.os.SystemClock
import kotlinx.coroutines.*
import org.json.JSONArray
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.Proxy
import java.net.URL
import kotlin.random.Random

/** OSC is restricted to the camera's actual Wi-Fi interface. Mobile data stays on its normal route. */
internal class InstaCamera(context: Context, private val scope: CoroutineScope, private val update: (CameraStatus) -> Unit) {
    private val connectivity = context.getSystemService(ConnectivityManager::class.java)
    private var monitor: Job? = null
    private var serial = ""
    private var current = CameraStatus(brand=2, name="Insta360")
    private var pending: Boolean? = null
    private var seenAt = 0L
    private var startAt: Long? = null

    fun stop() {
        monitor?.cancel(); monitor=null
        serial=""; pending=null; startAt=null; seenAt=0L
    }
    fun connect() {
        stop()
        current = CameraStatus(brand=2,state=1,name="Insta360")
        update(current)
        monitor = scope.launch {
            while (isActive) {
                try {
                    val info=request("/osc/info")
                    val vendor=info.optString("manufacturer").lowercase().filter { it.isLetterOrDigit() }
                    val model=info.optString("model")
                    val cameraId=info.optString("serialNumber")
                    require(vendor in setOf("arashivision","arashivisioninc","insta360") && cameraId.isNotBlank())
                    if (serial!=cameraId) {
                        serial=cameraId; pending=null; startAt=null
                        current=CameraStatus(2,9,model.ifBlank { "Insta360" },token=Random.nextLong(1,0x100000000L))
                    }
                    val request = pending
                    pending = null
                    if (request!=null) {
                        if (request) execute("camera.setOptions", JSONObject().put("options",JSONObject().put("captureMode","video")))
                        execute(if(request) "camera.startCapture" else "camera.stopCapture")
                    }
                    val battery=request("/osc/state",JSONObject()).optJSONObject("state")?.optDouble("batteryLevel") ?: Double.NaN
                    val options=execute("camera.getOptions",JSONObject().put("optionNames",JSONArray(listOf("captureStatus","captureMode"))),tolerateError=true)
                        .optJSONObject("results")?.optJSONObject("options")
                    val state=when {
                        options?.optString("captureStatus")=="idle" -> 3
                        options?.optString("captureStatus")=="shooting" && options.optString("captureMode")=="video" -> 4
                        else -> 9
                    }
                    seenAt=SystemClock.elapsedRealtime()
                    if (state!=4) startAt=null else if (request==true) startAt=seenAt
                    current=current.copy(state=state,battery=if(battery in 0.0..1.0) (battery*100).toInt() else 255,
                        seconds=startAt?.let { (seenAt-it)/1000 } ?: 0xffffffffL)
                } catch (error: CancellationException) { throw error }
                catch (_: Exception) {
                    serial=""; pending=null; startAt=null; seenAt=0
                    current=CameraStatus(2,2,"Insta360")
                }
                update(current)
                delay(1_200)
            }
        }
    }
    fun record(start: Boolean): Boolean {
        if (current.state!=(if(start) 3 else 4) || SystemClock.elapsedRealtime()-seenAt>4_500 || pending!=null) return false
        pending=start; current=current.copy(state=if(start) 5 else 6); update(current); return true
    }
    private suspend fun execute(name:String, params:JSONObject?=null,tolerateError:Boolean=false):JSONObject {
        val cmd=JSONObject().put("name",name)
        if(params!=null) cmd.put("parameters",params)
        var reply=request("/osc/commands/execute",cmd)
        val limit=SystemClock.elapsedRealtime()+6500
        while(reply.optString("state")=="inProgress") {
            val id=reply.optString("id"); require(id.isNotBlank() && SystemClock.elapsedRealtime()<limit)
            delay(450); reply=request("/osc/commands/status",JSONObject().put("id",id))
        }
        require(reply.optString("name")==name && (reply.optString("state")=="done" || tolerateError && reply.optString("state")=="error"))
        return reply
    }
    @Suppress("DEPRECATION")
    private suspend fun request(path:String, body:JSONObject?=null):JSONObject = withContext(Dispatchers.IO) {
        val network=connectivity.allNetworks.firstOrNull {
            connectivity.getNetworkCapabilities(it)?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)==true
        } ?: error("Wi-Fi unavailable")
        val http=network.openConnection(URL("http://192.168.42.1$path"),Proxy.NO_PROXY) as HttpURLConnection
        try {
            http.instanceFollowRedirects=false; http.connectTimeout=1800; http.readTimeout=2200; http.useCaches=false
            http.setRequestProperty("X-XSRF-Protected","1")
            if(body!=null) {
                http.requestMethod="POST"; http.doOutput=true
                http.setRequestProperty("Content-Type","application/json;charset=utf-8")
                http.outputStream.use { it.write(body.toString().toByteArray()) }
            }
            require(http.responseCode==200)
            val bytes=http.inputStream.use { input ->
                val buffer=ByteArray(16_385); var length=0
                while(length<buffer.size) {
                    val n=input.read(buffer,length,buffer.size-length); if(n<0) break
                    length+=n
                }
                require(length<buffer.size); buffer.copyOf(length)
            }
            JSONObject(String(bytes,Charsets.UTF_8))
        } finally { http.disconnect() }
    }
}
