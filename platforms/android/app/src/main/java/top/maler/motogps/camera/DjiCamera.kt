package top.maler.motogps.camera

import android.annotation.SuppressLint
import android.bluetooth.*
import android.bluetooth.le.*
import android.content.Context
import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Base64
import androidx.compose.runtime.*
import java.security.SecureRandom
import java.util.UUID
import top.maler.motogps.ble.hasBluetoothPermissions
import kotlin.random.Random

data class CameraStatus(val brand: Int = 0, val state: Int = 0, val name: String = "",
    val battery: Int = 255, val seconds: Long = 0xffffffffL, val token: Long = 0,
    val preRecording: Boolean = false) {
    fun wireState(peerCapabilities: Long): Int =
        if (state == 3 && preRecording && peerCapabilities and (1L shl 13) != 0L) 12 else state
    val recording get() = state == 4 || state == 8
    val description get() = when (state) {
        1 -> "正在连接"
        2 -> "请检查相机连接和录像模式"
        3 -> if (preRecording) "预录中" else "可以录像"
        4 -> "正在录像"
        5 -> "正在开始录像"
        6 -> "正在停止录像"
        7, 8 -> "相机指令未完成"
        9 -> "已连接，等待相机状态"
        else -> "未连接"
    }
}

@SuppressLint("MissingPermission")
internal class DjiCamera(private val context: Context, private val update: (CameraStatus) -> Unit) {
    private val manager = context.getSystemService(BluetoothManager::class.java)
    private val prefs = context.getSharedPreferences("action-camera", Context.MODE_PRIVATE)
    private val main = Handler(Looper.getMainLooper())
    private var gatt: BluetoothGatt? = null
    private var control: BluetoothGattCharacteristic? = null
    private var scanning = false
    private var sequence = 0
    private var token = 0L
    private var verified = false
    private var last = 0L
    private var status = CameraStatus()
    private var wanted: Boolean? = null
    private var commandTime = 0L
    private var commandSequence = 0
    private var incoming = byteArrayOf()
    private val writes = ArrayDeque<ByteArray>()
    private var writing = false
    private var mtu = 23
    var candidates by mutableStateOf<Map<String,String>>(emptyMap())
        private set
    var detail by mutableStateOf("")
        private set
    var pairingCode by mutableStateOf("")
        private set
    var active = false
        private set
    private var name = "DJI Osmo"
    private val service = uuid("fff0")
    private val notify = uuid("fff4")
    private val command = uuid("fff5")
    private fun uuid(s: String) = UUID.fromString("0000${s}-0000-1000-8000-00805f9b34fb")
    private fun emit(state: Int, battery: Int = 255, seconds: Long = 0xffffffffL, preRecording: Boolean = false) {
        status = CameraStatus(1,state,name,battery,seconds,token,preRecording)
        update(status)
    }
    fun activate() {
        active = true
        val known = prefs.getString("paired", null)
        if (known != null && context.hasBluetoothPermissions()) connect(known) else scan()
    }
    private val scanCallback = object: ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            if (!active || !scanning) return
            val deviceName = result.scanRecord?.deviceName ?: result.device.name.orEmpty()
            if (result.scanRecord?.serviceUuids?.any { it.uuid == service } != true &&
                !listOf("osmo","dji action","dji 360").any { deviceName.contains(it,true) }) return
            candidates = candidates + (result.device.address to deviceName.ifEmpty { "DJI Osmo" })
        }
        override fun onScanFailed(errorCode: Int) { scanning = false; detail = "搜索未完成，请重试" }
    }
    private val endScan = Runnable { stopScan(); if (candidates.isEmpty()) detail = "未发现相机，可开启相机无线连接后再搜索" }
    fun scan() {
        if (!active) return
        stopScan()
        if (!context.hasBluetoothPermissions()) { detail = "请允许蓝牙搜索"; return }
        val scanner = manager.adapter?.bluetoothLeScanner ?: run { detail = "请开启蓝牙"; return }
        candidates = emptyMap()
        detail = "正在搜索附近的 Osmo"
        scanning = runCatching { scanner.startScan(null, ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scanCallback); true }.getOrDefault(false)
        main.postDelayed(endScan, 12_000)
    }
    private fun stopScan() {
        main.removeCallbacks(endScan)
        if (scanning && context.hasBluetoothPermissions()) runCatching { manager.adapter?.bluetoothLeScanner?.stopScan(scanCallback) }
        scanning = false
    }
    private fun closeLink() {
        main.removeCallbacks(watch)
        main.removeCallbacks(reconnect)
        val old = gatt
        gatt = null
        runCatching { old?.disconnect(); old?.close() }
        verified = false; wanted = null; control = null; last = 0; mtu = 23
        pairingCode = ""; incoming = byteArrayOf(); writes.clear(); writing = false
    }
    private var wakeCallback: AdvertiseCallback? = null
    private fun stopWake() {
        wakeCallback?.let { cb -> runCatching { manager.adapter?.bluetoothLeAdvertiser?.stopAdvertising(cb) } }
        wakeCallback = null
    }
    fun wakeKnown() {
        val known = prefs.getString("paired",null) ?: return
        if (!active || verified || !context.hasBluetoothPermissions() ||
            (Build.VERSION.SDK_INT >= 31 && context.checkSelfPermission(Manifest.permission.BLUETOOTH_ADVERTISE) != PackageManager.PERMISSION_GRANTED)) return
        val bytes = known.split(':').mapNotNull { it.toIntOrNull(16)?.toByte() }
        val advertiser = manager.adapter?.bluetoothLeAdvertiser ?: return
        if(bytes.size != 6 || wakeCallback != null) return
        // The DJI reference uses a single manufacturer AD field: WKP followed
        // by the reversed target address. Android writes the first two bytes as
        // the little-endian manufacturer ID (0x4b57 = W,K).
        val payload = AdvertiseData.Builder().addManufacturerData(0x4b57,byteArrayOf(0x50)+bytes.reversed().toByteArray()).build()
        val config = AdvertiseSettings.Builder().setAdvertiseMode(AdvertiseSettings.ADVERTISE_MODE_LOW_LATENCY)
            .setConnectable(false).setTimeout(2_000).build()
        val cb = object : AdvertiseCallback() {
            override fun onStartFailure(errorCode: Int) { if (wakeCallback===this) wakeCallback=null }
        }
        wakeCallback=cb
        runCatching { advertiser.startAdvertising(config,payload,cb) }.onFailure { wakeCallback=null }
        main.postDelayed({ if (active && wakeCallback===cb) { stopWake(); if (!verified) connect(known) } },2_150)
    }
    fun stop() { active = false; stopWake(); stopScan(); closeLink(); token = 0; detail = "" }
    private var selected = ""
    private val reconnect = Runnable { if (active && selected == prefs.getString("paired",null)) connect(selected) }
    private fun fail(reason: String) {
        closeLink(); token = 0
        detail = reason; emit(2)
        if (active && selected == prefs.getString("paired",null)) main.postDelayed(reconnect,8_000)
    }
    fun connect(address: String) {
        if (!active || !context.hasBluetoothPermissions()) return
        stopScan(); closeLink()
        selected = address
        val remote = runCatching { manager.adapter?.getRemoteDevice(address) }.getOrNull() ?: return
        name = candidates[address] ?: remote.name ?: "DJI Osmo"
        token = Random.nextLong(1,0x100000000L)
        detail = "正在连接 $name"; emit(1)
        gatt = runCatching { remote.connectGatt(context,false,callback,BluetoothDevice.TRANSPORT_LE) }.getOrNull()
        if (gatt == null) { fail("无法建立相机连接"); return }
        last = SystemClock.elapsedRealtime()
        main.postDelayed(watch,2_000)
    }
    private val watch = object : Runnable {
        override fun run() {
            if (gatt == null) return
            val age = SystemClock.elapsedRealtime()-last
            if (age > if (verified) 12_000 else 45_000) { fail("相机连接超时"); return }
            if (verified && age > 5_000 && status.state != 9) emit(9)
            if (wanted != null && SystemClock.elapsedRealtime()-commandTime > 5_000) wanted=null
            main.postDelayed(this,2_000)
        }
    }
    private fun post(link: BluetoothGatt, action: () -> Unit) { main.post { if (gatt === link && active) action() } }
    private val callback = object: BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, state: Int) = post(g) {
            if (status != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) fail("相机连接已断开")
            else if (state == BluetoothProfile.STATE_CONNECTED && !g.requestMtu(185)) g.discoverServices()
        }
        override fun onMtuChanged(g: BluetoothGatt, value: Int, status: Int) = post(g) {
            if (status == 0) mtu=value
            if (!g.discoverServices()) fail("读取相机服务失败")
        }
        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) = post(g) {
            val svc=g.getService(service)
            control=svc?.getCharacteristic(command)
            val ch=svc?.getCharacteristic(notify)
            val desc=ch?.getDescriptor(uuid("2902"))
            if (status!=0 || control==null || ch==null || desc==null || !g.setCharacteristicNotification(ch,true)) {
                fail("该设备未提供 Osmo 遥控服务")
            } else {
                desc.value=BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                if (!g.writeDescriptor(desc)) fail("无法订阅相机状态")
            }
        }
        override fun onDescriptorWrite(g: BluetoothGatt, desc: BluetoothGattDescriptor, status: Int) = post(g) {
            if (status != 0) { fail("无法订阅相机状态"); return@post }
            val identity=prefs.getString("remote",null)?.let { Base64.decode(it,Base64.NO_WRAP) }
                ?: ByteArray(16).also { SecureRandom().nextBytes(it); prefs.edit().putString("remote",Base64.encodeToString(it,Base64.NO_WRAP)).apply() }
            val known = selected == prefs.getString("paired",null)
            val code=Random.nextInt(1000,10000)
            pairingCode=if (known) "" else code.toString()
            detail=if (known) "正在恢复已配对相机" else "请在相机上确认配对码"
            enqueue(0,0x19,2,byteArrayOf(1,0,0,0,16)+identity+byteArrayOf(0,0,0,0,0,if(known) 0 else 1,
                code.toByte(),(code shr 8).toByte(),0,0,0,0))
        }
        override fun onCharacteristicChanged(g: BluetoothGatt,ch: BluetoothGattCharacteristic) {
            val bytes=ch.value?.clone() ?: return
            post(g) { if(ch.uuid == notify) incoming=DjiWire.consume(incoming+bytes,::receive) }
        }
        override fun onCharacteristicWrite(g: BluetoothGatt,ch: BluetoothGattCharacteristic,status: Int) = post(g) {
            writing=false
            if(status!=0) fail("无法写入相机指令") else pump()
        }
    }

    private fun enqueue(set:Int, cmd:Int, kind:Int, data:ByteArray, id:Int = ++sequence): Int {
        val packet = DjiWire(set,cmd,kind,id,data).encode()
        if (packet.size > mtu-3) { fail("相机蓝牙传输长度不足，请重连"); return -1 }
        writes.addLast(packet); pump(); return id and 65535
    }
    private fun pump() {
        val ch = control ?: return
        if(writing || writes.isEmpty()) return
        val bytes=writes.removeFirst()
        ch.writeType=if(ch.properties and BluetoothGattCharacteristic.PROPERTY_WRITE != 0) BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT else BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        ch.value=bytes
        writing=true
        if(gatt?.writeCharacteristic(ch)!=true) fail("相机写入繁忙，请重新连接")
    }
    private fun receive(p: DjiWire) {
        if (!verified && p.set==0 && p.command==0x19) {
            if (p.kind and 0x20!=0) {
                if(p.body.size>=5 && p.body[4].toInt()!=0) fail("相机拒绝配对")
                return
            }
            val i=listOf(26,25).firstOrNull { p.body.size>=it+4 && p.body[it].toInt()==2 } ?: return
            if(DjiWire.word(p.body,i+1)!=0) { fail("相机未确认配对"); return }
            verified=true; pairingCode=""; detail="等待相机状态"
            enqueue(0,0x19,0x20,byteArrayOf(1,0,0,0,0,0,0,0,0),p.sequence)
            enqueue(0x1d,5,0,byteArrayOf(3,20,0,0,0,0)); emit(9); return
        }
        if (!verified || p.set!=0x1d) return
        if (p.kind and 0x20!=0 && p.command==3 && p.sequence==commandSequence && p.body.firstOrNull()?.toInt()!=0) {
            wanted=null; detail="相机拒绝了录像指令"
        }
        val d=p.body
        if(p.kind and 0x20!=0 || p.command!=2 || d.size<7) return
        val mode=d[0].toInt() and 255
        val video=mode in setOf(0,1,2,0x0a,0x28,0x34,0x38,0x3a,0x3c,0x41,0x43,0x44,0x4a)
        // Optional fields at offsets 28–37 are missing from some Osmo firmware.
        val recording = video && d[1].toInt() == 3
        val reason = when {
            recording -> null
            !video -> "请在相机上切到录像模式"
            d.getOrNull(30)?.toInt() in listOf(2,3) -> "相机温度过高"
            d.getOrNull(28)?.toInt() == 3 -> "相机休眠中"
            d[1].toInt()==2 -> "请退出相机回放"
            d[1].toInt() in listOf(0,1,5) -> null
            else -> "等待相机就绪"
        }
        val actual = if (recording) 4 else if (reason == null) 3 else 2
        last=SystemClock.elapsedRealtime()
        if(selected!=prefs.getString("paired",null)) prefs.edit().putString("paired",selected).apply()
        if(wanted==(actual==4) || last-commandTime>5_000) wanted=null
        val battery = d.getOrNull(37)?.toInt()?.and(255)?.takeIf { it<=100 } ?: 255
        val seconds=if(actual==4) DjiWire.word(d,5).toLong() else 0xffffffffL
        val phase=wanted?.let { if(it) 5 else 6 } ?: actual
        emit(phase, battery, seconds, preRecording = actual == 3 && d[1].toInt() == 5)
        detail = reason ?: status.description
    }
    fun record(start: Boolean): Boolean {
        if (!verified || status.state != (if(start) 3 else 4) || SystemClock.elapsedRealtime()-last>=4_000 || wanted!=null || writing || writes.isNotEmpty()) return false
        wanted=start; commandTime=SystemClock.elapsedRealtime()
        commandSequence=enqueue(0x1d,3,2,byteArrayOf(0,0,0xff.toByte(),0x33,if(start) 0 else 1,0,0,0,0))
        if (commandSequence<0 || !verified) return false
        emit(if(start) 5 else 6,status.battery,status.seconds); return true
    }
}
