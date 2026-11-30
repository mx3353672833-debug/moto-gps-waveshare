package top.maler.motogps.camera

import android.content.Context
import androidx.compose.runtime.*
import kotlinx.coroutines.CoroutineScope

class ActionCameras(context: Context, scope: CoroutineScope) {
    private val settings=context.getSharedPreferences("action-camera",Context.MODE_PRIVATE)
    var selection by mutableIntStateOf(settings.getInt("brand",0))
        private set
    var status by mutableStateOf(CameraStatus())
        private set
    var onUpdate: ((CameraStatus)->Unit)?=null
    private fun publish(value:CameraStatus) { status=value; onUpdate?.invoke(value) }
    private val dji=DjiCamera(context,::publish)
    private val insta=InstaCamera(context,scope,::publish)
    val candidates get()=dji.candidates
    val pairingCode get()=dji.pairingCode
    val detail get()= if(selection==1) dji.detail else status.description
    fun select(brand:Int) {
        dji.stop(); insta.stop(); selection=brand
        settings.edit().putInt("brand",brand).apply()
        publish(CameraStatus(brand=brand))
        when (brand) { 1 -> dji.activate(); 2 -> insta.connect() }
    }
    fun restore() { if(selection!=0) select(selection) }
    fun onRoundDisplayReady() { if(selection==1) dji.wakeKnown() }
    fun search()=dji.scan()
    fun pair(address:String)=dji.connect(address)
    fun record(start:Boolean, token:Long=status.token):Boolean {
        if (token==0L || token!=status.token) return false
        return when(selection) { 1 -> dji.record(start); 2 -> insta.record(start); else -> false }
    }
}
