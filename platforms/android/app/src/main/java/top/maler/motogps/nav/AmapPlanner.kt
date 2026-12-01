package top.maler.motogps.nav

import android.content.Context
import android.os.SystemClock
import android.view.View
import com.amap.api.maps.MapsInitializer
import com.amap.api.navi.*
import com.amap.api.navi.model.AMapNaviLocation
import com.amap.api.navi.model.NaviInfo
import top.maler.motogps.core.NavCoreSnapshot
import top.maler.motogps.model.ChinaCoordinateTransform
import top.maler.motogps.model.GCJ02Point

class AmapPlanner(private val context: Context, private val publish: (NavCoreSnapshot) -> Unit,
                  private val failure: (String) -> Unit) : SimpleNaviListener(), INaviInfoCallback {
    private var session: AMapNavi? = null
    private var info: NaviInfo? = null
    private var generation = 0L
    private var instruction = ""

    fun open(mode: AmapNaviType) {
        MapsInitializer.updatePrivacyShow(context, true, true)
        MapsInitializer.updatePrivacyAgree(context, true)
        val options = AmapNaviParams(null, null, null, mode, AmapPageType.ROUTE)
        options.setNaviMode(com.amap.api.navi.enums.NaviType.GPS)
        AmapNaviPage.getInstance().showRouteActivity(context, options, this)
    }

    override fun onStartNavi(type: Int) {
        if (session != null) return
        session = AMapNavi.getInstance(context)
        session?.addAMapNaviListener(this)
    }

    override fun onNaviInfoUpdate(value: NaviInfo?) { info = value }
    override fun onLocationChange(location: AMapNaviLocation?) {
        val fix = location?.coord ?: return
        val path = session?.naviPath ?: return
        val guidance = info ?: return
        val position = ChinaCoordinateTransform.gcj02ToWgs84(GCJ02Point(fix.longitude, fix.latitude))
        val points = path.steps?.getOrNull(location.curStepIndex)?.links?.drop(location.curLinkIndex.coerceAtLeast(0))
            ?.asSequence()?.flatMapIndexed { index, link -> link.coords.orEmpty().asSequence().drop(if (index == 0) location.curPointIndex.coerceAtLeast(0) else 0) }
            ?.take(23)?.map { listOf(it.latitude, it.longitude) }?.toList().orEmpty()
        publish(NavCoreSnapshot(stateName = "navigating", networkName = "online", hasDestination = true,
            hasUsableFix = true, gnssStale = false, positionLatitudeDeg = position.latitudeDeg, positionLongitudeDeg = position.longitudeDeg,
            speedMps = location.speed.toDouble(), headingDeg = location.bearing.toDouble(), horizontalAccuracyM = location.accuracy.toDouble(),
            hasRouteView = points.isNotEmpty(), routeViewOriginLatitudeDeg = fix.latitude, routeViewOriginLongitudeDeg = fix.longitude,
            routeViewPoints = listOf(listOf(fix.latitude, fix.longitude)) + points, routeId = path.pathid.toString(), routeGeneration = generation,
            routeProgressM = (path.allLength - guidance.pathRetainDistance).coerceAtLeast(0).toDouble(), totalDistanceM = path.allLength.toDouble(),
            remainingDistanceM = guidance.pathRetainDistance.toDouble(), remainingDurationS = guidance.pathRetainTime.toLong(),
            hasNextManeuver = true, maneuverId = guidance.curStep.toLong() + 1, distanceToManeuverM = guidance.curStepRetainDistance.toDouble(),
            roadName = guidance.currentRoadName.orEmpty(), instructionText = instruction, nowMs = SystemClock.elapsedRealtime()))
    }
    override fun onExitPage(type: Int) {
        session?.removeAMapNaviListener(this)
        if (session != null) publish(NavCoreSnapshot())
        session = null
        info = null
    }
    override fun onGetNavigationText(text: String?) { instruction = text.orEmpty() }
    override fun onCalculateRouteSuccess(ids: IntArray?) { generation++; info = null }
    override fun onInitNaviFailure() = failure("高德导航初始化失败")
    override fun onCalculateRouteFailure(code: Int) = failure("高德算路失败（$code）")
    override fun onArriveDestination(emulator: Boolean) { }
    override fun onStopSpeaking() { }
    override fun onReCalculateRoute(reason: Int) { }
    override fun onStrategyChanged(strategy: Int) { }
    override fun onArrivedWayPoint(index: Int) { }
    override fun onMapTypeChanged(type: Int) { }
    override fun onNaviDirectionChanged(direction: Int) { }
    override fun onDayAndNightModeChanged(mode: Int) { }
    override fun onBroadcastModeChanged(mode: Int) { }
    override fun onScaleAutoChanged(enabled: Boolean) { }
    override fun getCustomMiddleView(): View? = null
    override fun getCustomNaviView(): View? = null
    override fun getCustomNaviBottomView(): View? = null
}
