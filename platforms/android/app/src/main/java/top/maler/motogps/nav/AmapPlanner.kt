package top.maler.motogps.nav

import android.content.Context
import android.os.SystemClock
import android.view.View
import com.amap.api.maps.MapsInitializer
import com.amap.api.navi.AMapNavi
import com.amap.api.navi.AmapNaviParams
import com.amap.api.navi.AmapNaviType
import com.amap.api.navi.AmapPageType
import com.amap.api.navi.AmapNaviPage
import com.amap.api.navi.INaviInfoCallback
import com.amap.api.navi.SimpleNaviListener
import com.amap.api.navi.enums.IconType
import com.amap.api.navi.enums.NaviType
import com.amap.api.navi.model.AMapLaneInfo
import com.amap.api.navi.model.AMapNaviCameraInfo
import com.amap.api.navi.model.AMapNaviLocation
import com.amap.api.navi.model.AMapNaviPath
import com.amap.api.navi.model.NaviInfo
import com.amap.api.navi.model.NaviLatLng
import top.maler.motogps.core.NavCoreSnapshot
import top.maler.motogps.model.ChinaCoordinateTransform
import top.maler.motogps.model.GCJ02Point
import kotlin.math.cos

/** Projects the SDK's live navigation onto the same round-screen snapshot used by the gateway. */
class AmapPlanner(
    private val context: Context,
    private val publish: (NavCoreSnapshot) -> Unit,
    private val failure: (String) -> Unit,
) : SimpleNaviListener(), INaviInfoCallback {
    private var session: AMapNavi? = null
    private var info: NaviInfo? = null
    private var location: AMapNaviLocation? = null
    private var generation = 1L
    private var arrived = false
    private var instruction = ""
    private var lanes: List<Int> = emptyList()
    private var cameras: List<AMapNaviCameraInfo> = emptyList()

    fun open(mode: AmapNaviType) {
        // The caller shows the privacy notice and asks for consent before opening the SDK.
        MapsInitializer.updatePrivacyShow(context, true, true)
        MapsInitializer.updatePrivacyAgree(context, true)
        val options = AmapNaviParams(null, null, null, mode, AmapPageType.ROUTE)
        options.setNaviMode(NaviType.GPS)
        AmapNaviPage.getInstance().showRouteActivity(context, options, this)
    }

    override fun onStartNavi(type: Int) {
        if (session != null) return
        session = AMapNavi.getInstance(context)
        session?.addAMapNaviListener(this)
    }

    override fun onNaviInfoUpdate(value: NaviInfo?) {
        info = value
        publishPosition()
    }

    override fun onLocationChange(value: AMapNaviLocation?) {
        location = value
        publishPosition()
    }

    override fun showLaneInfo(value: AMapLaneInfo?) {
        val background = value?.backgroundLane ?: IntArray(0)
        val selection = value?.frontLane ?: IntArray(0)
        lanes = (0 until minOf(value?.laneCount ?: 0, background.size, 8)).map { index ->
            val base = background[index]
            val selected = selection.getOrElse(index) { 255 }
            val active = selected in 0..23
            128 or (if (active) 32 else 0) or (if (active) selected else base.takeIf { it in 0..23 } ?: 31)
        }
        publishPosition()
    }

    override fun hideLaneInfo() {
        lanes = emptyList()
        publishPosition()
    }

    override fun updateCameraInfo(value: Array<out AMapNaviCameraInfo>?) {
        cameras = value?.toList().orEmpty()
        publishPosition()
    }

    private fun publishPosition() {
        val current = location ?: return
        val fix = current.coord ?: return
        val path = session?.naviPath ?: return
        val guidance = info ?: return
        val position = ChinaCoordinateTransform.gcj02ToWgs84(GCJ02Point(fix.longitude, fix.latitude))
        val route = routeWindow(path, current, fix)
        val hints = if (route.size >= 2 && !arrived) {
            for (camera in path.allCameras.orEmpty() + cameras) markCamera(route, camera)
            roadHints(route)
        } else {
            emptyList()
        }
        val maneuver = maneuverName(guidance.iconType)
        publish(
            NavCoreSnapshot(
                stateName = if (arrived) "arrived" else "navigating",
                networkName = "online",
                hasDestination = true,
                hasUsableFix = true,
                gnssStale = false,
                positionLatitudeDeg = position.latitudeDeg,
                positionLongitudeDeg = position.longitudeDeg,
                speedMps = guidance.currentSpeed.coerceAtLeast(0) / 3.6,
                headingDeg = current.bearing.toDouble(),
                horizontalAccuracyM = current.accuracy.toDouble(),
                hasRouteView = route.size >= 2,
                routeViewOriginLatitudeDeg = fix.latitude,
                routeViewOriginLongitudeDeg = fix.longitude,
                routeViewPoints = route.map { listOf(it.point.latitude, it.point.longitude) },
                routeId = path.pathid.toString(),
                routeGeneration = generation,
                routeProgressM = (path.allLength - guidance.pathRetainDistance).coerceAtLeast(0).toDouble(),
                totalDistanceM = path.allLength.toDouble(),
                remainingDistanceM = guidance.pathRetainDistance.coerceAtLeast(0).toDouble(),
                remainingDurationS = guidance.pathRetainTime.coerceAtLeast(0).toLong(),
                hasNextManeuver = !arrived && maneuver != "unknown",
                maneuverId = guidance.curStep.toLong() + 1,
                maneuverTypeName = if (arrived) "unknown" else maneuver,
                distanceToManeuverM = guidance.curStepRetainDistance.coerceAtLeast(0).toDouble(),
                roadName = guidance.currentRoadName.orEmpty(),
                instructionText = instruction,
                trafficName = trafficNames[route.getOrNull(1)?.traffic ?: 0],
                nowMs = SystemClock.elapsedRealtime(),
                guidanceLanes = if (arrived) emptyList() else lanes,
                roadHints = hints,
            ),
        )
    }

    private data class RoadPoint(
        val point: NaviLatLng,
        val traffic: Int,
        var camera: Int = 0,
        var limitKph: Int = 0,
    )

    private fun routeWindow(path: AMapNaviPath, current: AMapNaviLocation, fix: NaviLatLng): MutableList<RoadPoint> {
        val route = mutableListOf(RoadPoint(fix, 0))
        val steps = path.steps.orEmpty()
        if (current.curStepIndex !in steps.indices) return route
        for (stepIndex in current.curStepIndex until steps.size) {
            val links = steps[stepIndex].links.orEmpty()
            val firstLink = if (stepIndex == current.curStepIndex) current.curLinkIndex.coerceAtLeast(0) else 0
            for (linkIndex in firstLink until links.size) {
                val link = links[linkIndex]
                val points = link.coords.orEmpty()
                val firstPoint = if (stepIndex == current.curStepIndex && linkIndex == firstLink) {
                    current.curPointIndex.coerceAtLeast(0)
                } else {
                    0
                }
                for (index in firstPoint until points.size) {
                    val point = points[index]
                    val previous = route.last().point
                    if (previous.latitude == point.latitude && previous.longitude == point.longitude) continue
                    route += RoadPoint(point, link.trafficStatus.coerceIn(0, trafficNames.lastIndex))
                    if (route.size == 24) return route
                }
            }
        }
        return route
    }

    private fun markCamera(route: MutableList<RoadPoint>, camera: AMapNaviCameraInfo) {
        val eastScale = 111_200 * cos(Math.toRadians(camera.y))
        var distanceSquared = 20.0 * 20.0
        var bestIndex = -1
        var bestFraction = 0.0
        for (index in 1 until route.size) {
            val previous = route[index - 1].point
            val next = route[index].point
            val east = (previous.longitude - camera.x) * eastScale
            val north = (previous.latitude - camera.y) * 111_200
            val dx = (next.longitude - previous.longitude) * eastScale
            val dy = (next.latitude - previous.latitude) * 111_200
            val lengthSquared = dx * dx + dy * dy
            if (lengthSquared < 0.01) continue
            val fraction = -(east * dx + north * dy) / lengthSquared
            if ((index == 1 && fraction <= 0) || (index == route.lastIndex && fraction > 1)) continue
            val along = fraction.coerceIn(0.0, 1.0)
            val x = east + along * dx
            val y = north + along * dy
            val error = x * x + y * y
            if (error < distanceSquared) {
                distanceSquared = error
                bestIndex = index
                bestFraction = along
            }
        }
        if (bestIndex < 0) return
        if (bestFraction <= 0.01 && bestIndex > 1) {
            bestIndex--
        } else if (bestFraction > 0.01 && bestFraction < 0.99) {
            val previous = route[bestIndex - 1].point
            val next = route[bestIndex].point
            val point = NaviLatLng(
                previous.latitude + bestFraction * (next.latitude - previous.latitude),
                previous.longitude + bestFraction * (next.longitude - previous.longitude),
            )
            route.add(bestIndex, RoadPoint(point, route[bestIndex].traffic))
            if (route.size > 24) route.removeAt(route.lastIndex)
        }
        val target = route[bestIndex]
        val limit = camera.cameraSpeed.takeIf { it in 1..255 } ?: 0
        if (limit > 0 || target.camera == 0) {
            target.camera = if (camera.cameraType in 0..11) camera.cameraType + 2 else 1
            target.limitKph = limit
        }
    }

    private fun roadHints(route: List<RoadPoint>): List<Int> {
        val cameraWithLimit = route.indexOfFirst { it.limitKph > 0 }
        val hints = mutableListOf(if (cameraWithLimit >= 0) 0x80 else 0, 0, 0)
        for (point in route) {
            hints += point.traffic or ((point.camera and 1) shl 3) or ((point.camera shr 1) shl 5)
        }
        if (cameraWithLimit >= 0) {
            hints += cameraWithLimit
            hints += route[cameraWithLimit].limitKph
        }
        return hints
    }

    override fun onExitPage(type: Int) {
        val active = session != null
        session?.removeAMapNaviListener(this)
        session = null
        info = null
        location = null
        lanes = emptyList()
        cameras = emptyList()
        if (active) publish(NavCoreSnapshot())
    }

    override fun onGetNavigationText(text: String?) { instruction = text.orEmpty() }
    override fun onCalculateRouteSuccess(ids: IntArray?) {
        generation++
        arrived = false
        info = null
        lanes = emptyList()
        cameras = emptyList()
    }
    override fun onInitNaviFailure() = failure("高德导航初始化失败")
    override fun onCalculateRouteFailure(code: Int) = failure("高德算路失败（$code）")
    override fun onArriveDestination(emulator: Boolean) {
        arrived = true
        publishPosition()
    }
    override fun onStopSpeaking() {}
    override fun onReCalculateRoute(type: Int) {}
    override fun onStrategyChanged(type: Int) {}
    override fun onArrivedWayPoint(index: Int) {}
    override fun onMapTypeChanged(type: Int) {}
    override fun onNaviDirectionChanged(type: Int) {}
    override fun onDayAndNightModeChanged(type: Int) {}
    override fun onBroadcastModeChanged(type: Int) {}
    override fun onScaleAutoChanged(enabled: Boolean) {}
    override fun getCustomMiddleView(): View? = null
    override fun getCustomNaviView(): View? = null
    override fun getCustomNaviBottomView(): View? = null

    companion object {
        private val trafficNames = listOf("unknown", "free_flow", "slow", "congested", "severe")

        private fun maneuverName(icon: Int) = when (icon) {
            IconType.STRAIGHT -> "continue"
            IconType.LEFT -> "left"
            IconType.RIGHT -> "right"
            IconType.LEFT_FRONT -> "slight_left"
            IconType.RIGHT_FRONT -> "slight_right"
            IconType.LEFT_BACK -> "sharp_left"
            IconType.RIGHT_BACK -> "sharp_right"
            IconType.LEFT_TURN_AROUND -> "u_turn_left"
            IconType.U_TURN_RIGHT -> "u_turn_right"
            IconType.ENTER_ROUNDABOUT -> "roundabout"
            IconType.OUT_ROUNDABOUT -> "exit"
            IconType.ARRIVED_DESTINATION -> "arrive"
            else -> "unknown"
        }
    }
}
