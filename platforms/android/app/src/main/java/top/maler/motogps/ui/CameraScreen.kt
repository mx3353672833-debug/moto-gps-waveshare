package top.maler.motogps.ui

import android.content.Intent
import android.provider.Settings
import androidx.compose.foundation.Image
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.layout.ContentScale
import top.maler.motogps.R
import androidx.compose.foundation.background
import androidx.compose.foundation.selection.selectable
import androidx.compose.ui.semantics.Role
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material3.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import top.maler.motogps.app.AppModel
import top.maler.motogps.ble.hasBluetoothPermissions

@Composable
fun RecordingIndicator(model: AppModel, open: () -> Unit) {
    if (!model.cameras.status.recording) return
    TextButton(onClick = open) {
        Box(Modifier.size(8.dp).background(MotoColors.Red,CircleShape))
        Spacer(Modifier.width(6.dp))
        Text("录像中",color=MaterialTheme.colorScheme.onSurface)
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun CameraScreen(model: AppModel, permission: () -> Unit, onBack: () -> Unit) {
    val cameras=model.cameras
    val ctx=LocalContext.current
    Scaffold(topBar={
        TopAppBar(title={ Text("运动相机") },navigationIcon={
            IconButton(onClick=onBack) { Icon(Icons.AutoMirrored.Filled.ArrowBack,contentDescription="返回") }
        })
    }) { padding ->
        LazyColumn(Modifier.fillMaxSize(), contentPadding=PaddingValues(start=18.dp,end=18.dp,
            top=padding.calculateTopPadding()+12.dp,bottom=padding.calculateBottomPadding()+24.dp),
            verticalArrangement=Arrangement.spacedBy(14.dp)) {
            items(2) { i ->
                val brand=i+1
                val dji=brand==1
                val selected=cameras.selection==brand
                Surface(
                    modifier = Modifier.fillMaxWidth().selectable(selected, role = Role.RadioButton) {
                        if (!selected) cameras.select(brand)
                    },
                    color = Color.White,
                    shape = RoundedCornerShape(20.dp),
                ) {
                    Row(
                        Modifier.fillMaxWidth().padding(start=18.dp,end=12.dp,top=12.dp,bottom=12.dp),
                        verticalAlignment=Alignment.CenterVertically,
                    ) {
                        Column(Modifier.weight(0.9f)) {
                            Text(if(dji) "DJI Osmo" else "Insta360",style=MaterialTheme.typography.headlineSmall,
                                color=Color(0xff202427),fontWeight=FontWeight.Bold)
                            Spacer(Modifier.height(5.dp))
                            Text(if(dji) "通过蓝牙连接" else "通过相机热点连接",style=MaterialTheme.typography.bodyMedium,color=Color(0xff32373a))
                        }
                        Box(Modifier.weight(1.15f).height(146.dp),contentAlignment=Alignment.Center) {
                            Image(painterResource(if(dji) R.drawable.dji_osmo else R.drawable.insta_x4),
                                contentDescription=if(dji) "Osmo Action 4" else "Insta360 X4",
                                contentScale=ContentScale.Fit,modifier=Modifier.fillMaxSize())
                            if(selected) Icon(Icons.Filled.CheckCircle,contentDescription="已选择",
                                tint=Color(0xff252b2e),modifier=Modifier.align(Alignment.TopEnd).size(20.dp))
                        }
                    }
                }
            }
            if(cameras.selection!=0) item {
                Column(verticalArrangement=Arrangement.spacedBy(10.dp),modifier=Modifier.padding(top=8.dp)) {
                    if(cameras.selection==1) {
                        Text(cameras.detail.ifBlank { "打开相机的无线连接，然后搜索。" },style=MaterialTheme.typography.bodyLarge)
                        if(cameras.pairingCode.isNotBlank()) Text(cameras.pairingCode,style=MaterialTheme.typography.displaySmall)
                        cameras.candidates.forEach { (id,name) ->
                            OutlinedButton(onClick={ cameras.pair(id) },modifier=Modifier.fillMaxWidth()) { Text(name) }
                        }
                        OutlinedButton(onClick={ if(ctx.hasBluetoothPermissions()) cameras.search() else permission() }) {
                            Text(if(ctx.hasBluetoothPermissions()) "搜索附近相机" else "允许蓝牙搜索")
                        }
                    } else {
                        Text("加入相机的 Wi-Fi 热点后，Glimpse 会自动连接。")
                        OutlinedButton(onClick={ ctx.startActivity(Intent(Settings.ACTION_WIFI_SETTINGS)) }) { Text("打开 Wi-Fi 设置") }
                        Text(cameras.status.description, style=MaterialTheme.typography.bodyMedium)
                    }
                    if(cameras.selection==1 && cameras.status.state in 3..6) {
                        Text("在相机上开启预录。下次圆屏连接时，Glimpse 将尝试唤醒已配对的 Osmo。", style=MaterialTheme.typography.bodyMedium)
                    }
                    if(cameras.status.state in 3..6) {
                        Button(onClick={ cameras.record(!cameras.status.recording) },enabled=cameras.status.state in 3..4) {
                            Text(if(cameras.status.recording) "停止录像" else "开始录像")
                        }
                    }
                    TextButton(onClick={ cameras.select(0) }) { Text("断开并停止自动连接") }
                }
            }
        }
    }
}
