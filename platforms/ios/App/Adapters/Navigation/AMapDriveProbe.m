#if DEBUG
#import "AMapDriveProbe.h"
#import "MotoSnapshotInternal.h"
#import <AMapFoundationKit/AMapServices.h>
#import <AMapNaviKit/AMapNaviKit.h>
#import <AMapNaviKit/AMapNaviManagerConfig.h>

@interface AMapDriveProbe () <AMapNaviDriveManagerDelegate, AMapNaviDriveDataRepresentable>
@property(nonatomic, copy) void (^report)(NSString *);
@property(nonatomic, strong) AMapNaviDriveManager *manager;
@property(nonatomic, copy) void (^publish)(MotoNavCoreSnapshot *);
@property(nonatomic, strong) AMapNaviInfo *info;
@property(nonatomic, strong) AMapNaviLocation *location;
@property(nonatomic, copy) NSString *routeID;
@property(nonatomic, copy) NSData *lanes;
@property(nonatomic, copy) NSArray<AMapNaviCameraInfo *> *cameras;
@property(nonatomic, strong) AMapNaviServiceAreaInfo *facility;
@end

@implementation AMapDriveProbe
- (void)start:(void (^)(MotoNavCoreSnapshot *))publish failure:(void (^)(NSString *))report {
    [self stop];
    NSString *key = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MotoAMapKey"];
    if (key.length != 32) { report(@"请配置本机的高德 iOS Key"); return; }
    self.report = report;
    self.publish = publish;
    self.page = @"navigation";
    self.routeID = NSUUID.UUID.UUIDString;
    AMapNaviManagerConfig *config = [AMapNaviManagerConfig sharedConfig];
    [config updatePrivacyShow:AMapPrivacyShowStatusDidShow privacyInfo:AMapPrivacyInfoStatusDidContain];
    [config updatePrivacyAgree:AMapPrivacyAgreeStatusDidAgree];
    [AMapServices sharedServices].apiKey = key;
    self.manager = [AMapNaviDriveManager sharedInstance];
    self.manager.delegate = self;
    [self.manager addDataRepresentative:self];
    AMapNaviPoint *start = [AMapNaviPoint locationWithLatitude:36.659614 longitude:117.119454];
    AMapNaviPoint *end = [AMapNaviPoint locationWithLatitude:36.651436 longitude:116.925138];
    if (![self.manager calculateDriveRouteWithStartPoints:@[start] endPoints:@[end] wayPoints:nil drivingStrategy:AMapNaviDrivingStrategySingleDefault]) {
        report(@"SDK 未接受算路请求");
    }
}
- (void)driveManager:(AMapNaviDriveManager *)manager onCalculateRouteSuccessWithType:(AMapNaviRoutePlanType)type {
    if (manager != self.manager || !self.report) return;
    BOOL started = [manager startEmulatorNavi];
    NSLog(@"[MotoDemo] SDK route calculated: %ld m, emulator started=%d", (long)manager.naviRoute.routeLength, started);
    if (!started) self.report(@"高德模拟导航启动失败");
}
- (void)driveManager:(AMapNaviDriveManager *)manager onCalculateRouteFailure:(NSError *)error {
    [self driveManager:manager error:error];
}
- (void)driveManager:(AMapNaviDriveManager *)manager error:(NSError *)error {
    if (manager == self.manager && self.report) self.report([NSString stringWithFormat:@"%@ (%ld) %@", error.domain, (long)error.code, error.localizedDescription]);
}
- (void)driveManager:(AMapNaviDriveManager *)manager updateNaviInfo:(AMapNaviInfo *)info {
    if (manager != self.manager || !info) return;
    self.info = info;
    [self emitPosition:NO];
}
- (void)driveManager:(AMapNaviDriveManager *)manager updateNaviLocation:(AMapNaviLocation *)location {
    if (manager != self.manager || !location.coordinate) return;
    self.location = location;
    [self emitPosition:NO];
}
- (void)driveManagerDidEndEmulatorNavi:(AMapNaviDriveManager *)manager {
    if (manager == self.manager) [self emitPosition:YES];
}
- (void)driveManager:(AMapNaviDriveManager *)manager showLaneBackInfo:(NSString *)background laneSelectInfo:(NSString *)selected {
    if (manager != self.manager) return;
    NSDictionary *masks = @{@"0":@2,@"1":@1,@"2":@3,@"3":@4,@"4":@6,@"6":@5,@"7":@7};
    NSArray *back = [background componentsSeparatedByString:@"|"], *front = [selected componentsSeparatedByString:@"|"];
    NSMutableData *result = [NSMutableData data];
    if (back.count == front.count && back.count <= 8) {
        for (NSUInteger index = 0; index < back.count; index++) {
            NSNumber *base = masks[back[index]], *active = masks[front[index]];
            if (!base || (!active && ![front[index] isEqual:@"255"]) || (active.intValue & ~base.intValue)) { result.length = 0; break; }
            uint8_t lane = base.intValue | (active.intValue << 3);
            [result appendBytes:&lane length:1];
        }
    }
    self.lanes = result;
    [self emitPosition:NO];
}
- (void)driveManagerHideLaneInfo:(AMapNaviDriveManager *)manager {
    if (manager != self.manager) return;
    self.lanes = nil;
    [self emitPosition:NO];
}
- (void)emitPosition:(BOOL)arrived {
    AMapNaviLocation *fix = self.location;
    AMapNaviRoute *route = self.manager.naviRoute;
    if (!fix || !route || !self.publish) return;
    MotoNavCoreSnapshot *state = [MotoNavCoreSnapshot new];
    state.stateName = arrived ? @"arrived" : @"navigating";
    state.networkName = @"online";
    state.displayPageName = self.page;
    state.routeID = self.routeID;
    state.routeGeneration = 1;
    state.hasDestination = state.hasUsableFix = YES;
    state.routeViewOriginLatitudeDeg = fix.coordinate.latitude;
    state.routeViewOriginLongitudeDeg = fix.coordinate.longitude;
    state.speedMPS = MAX(0,fix.speed) / 3.6;
    state.headingDeg = MAX(0,fix.heading);
    state.horizontalAccuracyM = MAX(0,fix.accuracy);
    state.totalDistanceM = route.routeLength;
    state.remainingDistanceM = arrived ? 0 : (self.info ? self.info.routeRemainDistance : route.routeLength);
    state.routeProgressM = MAX(0,state.totalDistanceM-state.remainingDistanceM);
    state.remainingDurationS = MAX(0,self.info.routeRemainTime);
    state.trafficName = @"unknown";
    state.nowMs = (uint64_t)(NSDate.date.timeIntervalSince1970 * 1000);
    NSArray *turns = @[@"unknown",@"continue",@"left",@"right",@"slight_left",@"slight_right",@"sharp_left",@"sharp_right",@"u_turn_left",@"continue",@"continue",@"roundabout",@"exit"];
    NSUInteger turn = self.info.iconType;
    state.maneuverTypeName = turn == AMapNaviIconTypeArrivedDestination ? @"arrive" : (turn < turns.count ? turns[turn] : @"unknown");
    state.hasNextManeuver = self.info && !arrived && ![state.maneuverTypeName isEqualToString:@"unknown"];
    state.maneuverID = MAX(0,self.info.currentSegmentIndex) + 1;
    state.distanceToManeuverM = MAX(0,self.info.segmentRemainDistance);
    state.roadName = self.info.nextRoadName ?: @"";
    state.instructionText = @"";
    if (!arrived) state.guidanceLanes = self.lanes;
    NSMutableArray *points = [NSMutableArray array];
    uint16_t distance = (uint16_t)MIN(UINT16_MAX, MAX(0,self.facility.remainDistance));
    uint8_t prefix[] = {self.facility ? (uint8_t)(self.facility.type + 1) : 0, distance & 255, distance >> 8};
    NSMutableData *hints = [NSMutableData dataWithBytes:prefix length:sizeof(prefix)];
    __block uint8_t roadStatus = 0;
    void (^append)(AMapNaviPoint *) = ^(AMapNaviPoint *coord) {
        MotoNavPointValue *last = points.lastObject;
        if (last && last.latitudeDeg == coord.latitude && last.longitudeDeg == coord.longitude) return;
        MotoNavPointValue *point = [MotoNavPointValue new];
        point.latitudeDeg = coord.latitude;
        point.longitudeDeg = coord.longitude;
        [points addObject:point];
        [hints appendBytes:&roadStatus length:1];
    };
    append(fix.coordinate);
    NSUInteger segment = MAX(0,fix.currentSegmentIndex), link = MAX(0,fix.currentLinkIndex), point = MAX(0,fix.currentPointIndex)+1;
    for (; segment < route.routeSegments.count && points.count < 24; ++segment, link = 0) {
        NSArray<AMapNaviLink *> *links = route.routeSegments[segment].links;
        for (; link < links.count && points.count < 24; ++link, point = 0) {
            NSArray<AMapNaviPoint *> *coords = links[link].coordinates;
            NSInteger status = links[link].trafficStatus;
            roadStatus = status == AMapNaviRouteStatusFineOpen ? 1 : (status >= 1 && status <= 4 ? status : 0);
            if (points.count == 1) state.trafficName = @[@"unknown",@"free_flow",@"slow",@"congested",@"severe"][roadStatus];
            for (; point < coords.count && points.count < 24; ++point) append(coords[point]);
        }
    }
    state.routeViewPoints = points;
    void (^mark)(AMapNaviPoint *,uint8_t) = ^(AMapNaviPoint *coordinate,uint8_t flag) {
        if (!coordinate) return;
        double minimum = 15 * 15;
        NSInteger nearest = -1;
        for (NSUInteger index = 1; index < points.count; ++index) {
            MotoNavPointValue *point = points[index];
            double north = (point.latitudeDeg - coordinate.latitude) * 111200;
            double east = (point.longitudeDeg - coordinate.longitude) * 111200 * cos(coordinate.latitude * M_PI / 180);
            double squared = north*north + east*east;
            if (squared < minimum) { minimum = squared; nearest = index; }
        }
        if (nearest >= 0) ((uint8_t *)hints.mutableBytes)[3 + nearest] |= flag;
    };
    for (AMapNaviPoint *signal in route.routeTrafficLights) mark(signal,16);
    for (AMapNaviCameraInfo *camera in self.cameras ?: route.routeCameras) mark(camera.coordinate,8);
    if (!arrived && points.count >= 2) state.roadHints = hints;
    state.hasRouteView = points.count >= 2;
    self.publish(state);
}
- (void)driveManager:(AMapNaviDriveManager *)manager updateCameraInfos:(NSArray<AMapNaviCameraInfo *> *)cameras {
    if (manager != self.manager) return;
    self.cameras = cameras;
    [self emitPosition:NO];
}
- (void)driveManager:(AMapNaviDriveManager *)manager updateServiceAreaInfos:(NSArray<AMapNaviServiceAreaInfo *> *)facilities {
    if (manager != self.manager) return;
    self.facility = nil;
    for (AMapNaviServiceAreaInfo *item in facilities) {
        if (item.type < 0 || item.type > 2 || item.remainDistance < 0 || item.remainDistance > UINT16_MAX) continue;
        if (!self.facility || item.remainDistance < self.facility.remainDistance) self.facility = item;
    }
    [self emitPosition:NO];
}
- (void)stop {
    if (!self.manager) return;
    self.manager.delegate = nil;
    [self.manager removeDataRepresentative:self];
    [self.manager stopNavi];
    self.manager = nil;
    self.report = nil;
    self.publish = nil;
    self.location = nil;
    self.info = nil;
    self.cameras = nil;
    self.facility = nil;
    self.lanes = nil;
    [AMapNaviDriveManager destroyInstance];
}
@end
#endif
