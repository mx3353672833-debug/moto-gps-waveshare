#import "AMapDriveProbe.h"
#import "MotoSnapshotInternal.h"

#if __has_include(<AMapNaviKit/AMapNaviKit.h>)
#import <AMapFoundationKit/AMapServices.h>
#import <AMapNaviKit/AMapNaviKit.h>
#import <AMapNaviKit/AMapNaviManagerConfig.h>

@interface AMapDriveProbe () <AMapNaviDriveManagerDelegate, AMapNaviDriveDataRepresentable, AMapNaviCompositeManagerDelegate>
@property(nonatomic, strong) AMapNaviCompositeManager *planner;
@property(nonatomic, copy) void (^ended)(void);
@property(nonatomic) NSUInteger generation;
@property(nonatomic, copy) void (^report)(NSString *);
@property(nonatomic, strong) AMapNaviDriveManager *manager;
@property(nonatomic, copy) void (^publish)(MotoNavCoreSnapshot *);
@property(nonatomic, strong) AMapNaviInfo *info;
@property(nonatomic, strong) AMapNaviLocation *location;
@property(nonatomic, copy) NSString *routeID;
@property(nonatomic, copy) NSData *lanes;
@property(nonatomic) BOOL simulatorRunning;
@property(nonatomic) NSTimeInterval distanceLogTime;
@property(nonatomic, copy) NSArray<AMapNaviCameraInfo *> *cameras;
@property(nonatomic, strong) AMapNaviServiceAreaInfo *facility;
@end

@implementation AMapDriveProbe
+ (BOOL)hasConfiguration {
    NSString *key = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MotoAMapKey"];
    return key.length == 32;
}
- (BOOL)prepare:(void (^)(MotoNavCoreSnapshot *))publish failure:(void (^)(NSString *))report {
    [self stop];
    NSString *key = [NSBundle.mainBundle objectForInfoDictionaryKey:@"MotoAMapKey"];
    if (key.length != 32) { report(@"请配置本机的高德 iOS Key"); return NO; }
    self.report = report;
    self.publish = publish;
    if (!self.page.length) self.page = @"navigation";
    self.routeID = NSUUID.UUID.UUIDString;
    self.generation = 1;
    AMapNaviManagerConfig *config = [AMapNaviManagerConfig sharedConfig];
    [config updatePrivacyShow:AMapPrivacyShowStatusDidShow privacyInfo:AMapPrivacyInfoStatusDidContain];
    [config updatePrivacyAgree:AMapPrivacyAgreeStatusDidAgree];
    [AMapServices sharedServices].apiKey = key;
    self.manager = [AMapNaviDriveManager sharedInstance];
    [self.manager addDataRepresentative:self];
    return YES;
}
- (void)plan:(void (^)(MotoNavCoreSnapshot *))publish ended:(void (^)(void))ended failure:(void (^)(NSString *))report {
    if (![self prepare:publish failure:report]) return;
    self.ended = ended;
    self.planner = [AMapNaviCompositeManager new];
    self.planner.delegate = self;
    AMapNaviCompositeUserConfig *options = [AMapNaviCompositeUserConfig new];
    [options setMapShowTraffic:YES];
    [options setMultipleRouteNaviMode:YES];
    [self.planner presentRoutePlanViewControllerWithOptions:options];
}
- (void)compositeManager:(AMapNaviCompositeManager *)manager onCalculateRouteSuccessWithType:(AMapNaviRoutePlanType)type {
    self.generation++;
    self.info = nil;
    self.location = nil;
    self.lanes = nil;
    self.cameras = nil;
    self.facility = nil;
}
- (void)compositeManager:(AMapNaviCompositeManager *)manager didBackwardAction:(AMapNaviCompositeVCBackwardActionType)action {
    if (action == AMapNaviCompositeVCBackwardActionTypeDismiss && self.ended) self.ended();
}
- (void)compositeManager:(AMapNaviCompositeManager *)manager didArrivedDestination:(AMapNaviMode)mode {
    [self emitPosition:YES];
}
- (void)start:(void (^)(MotoNavCoreSnapshot *))publish failure:(void (^)(NSString *))report {
    if (![self prepare:publish failure:report]) return;
    self.manager.delegate = self;
    AMapNaviPoint *start = [AMapNaviPoint locationWithLatitude:36.659614 longitude:117.119454];
    AMapNaviPoint *end = [AMapNaviPoint locationWithLatitude:36.651436 longitude:116.925138];
    if (![self.manager calculateDriveRouteWithStartPoints:@[start] endPoints:@[end] wayPoints:nil drivingStrategy:AMapNaviDrivingStrategySingleDefault]) {
        report(@"SDK 未接受算路请求");
    }
}
- (void)driveManager:(AMapNaviDriveManager *)manager onCalculateRouteSuccessWithType:(AMapNaviRoutePlanType)type {
    if (manager != self.manager || !self.report) return;
    BOOL started = [manager startEmulatorNavi];
    NSUInteger withLimit = 0;
    for (AMapNaviCameraInfo *camera in manager.naviRoute.routeCameras) {
        if (camera.cameraSpeed > 0 && camera.cameraSpeed <= 255) ++withLimit;
    }
    NSLog(@"[MotoDemo] route cameras=%lu withNumericLimit=%lu", (unsigned long)manager.naviRoute.routeCameras.count, (unsigned long)withLimit);
    self.simulatorRunning = started;
    NSLog(@"[MotoDemo] SDK route calculated: %ld m, emulator started=%d", (long)manager.naviRoute.routeLength, started);
    if (!started) self.report(@"高德模拟导航启动失败");
}
- (void)driveManager:(AMapNaviDriveManager *)manager onCalculateRouteFailure:(NSError *)error {
    [self driveManager:manager error:error];
}
- (void)driveManager:(AMapNaviDriveManager *)manager error:(NSError *)error {
    if (manager == self.manager && self.simulatorRunning && error.code == AMapNaviErrorNoGPSPermission) return;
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
            uint8_t lane = base.intValue | (active.intValue << 3);
            if (!base || (!active && ![front[index] isEqual:@"255"]) || (active.intValue & ~base.intValue)) {
                BOOL selectedLane = ![front[index] isEqual:@"255"];
                NSString *value = selectedLane ? front[index] : back[index];
                NSInteger code = value.integerValue;
                BOOL known = code >= 0 && code <= 23 && [value isEqualToString:@(code).stringValue];
                lane = 128 | (known && selectedLane ? 32 : 0) | (known ? code : 31);
            }
            [result appendBytes:&lane length:1];
        }
    }
    if (![self.lanes isEqualToData:result]) NSLog(@"[MotoDemo] SDK junction lanes=%lu segment=%ld", (unsigned long)result.length,(long)self.info.currentSegmentIndex);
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
    state.routeGeneration = self.generation;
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
    NSInteger segmentIndex = fix.currentSegmentIndex;
    AMapNaviSegment *current = segmentIndex >= 0 && segmentIndex < (NSInteger)route.routeSegments.count ? route.routeSegments[segmentIndex] : nil;
    BOOL sameSegment = self.info && self.info.currentSegmentIndex == segmentIndex;
    NSInteger meters = sameSegment ? self.info.segmentRemainDistance : -1;
    NSUInteger turn = sameSegment && self.info.iconType != AMapNaviIconTypeNone ? self.info.iconType : current.iconType;
    if (meters <= 0 && current && fix.isMatchNaviPath && fix.currentLinkIndex >= 0 && fix.currentLinkIndex < (NSInteger)current.links.count) {
        AMapNaviLink *link = current.links[fix.currentLinkIndex];
        if (fix.currentPointIndex >= 0 && fix.currentPointIndex < (NSInteger)link.coordinates.count) {
            double remaining = 0;
            AMapNaviPoint *previous = fix.coordinate;
            for (NSUInteger index = (NSUInteger)fix.currentPointIndex + 1; index < link.coordinates.count; ++index) {
                AMapNaviPoint *next = link.coordinates[index];
                remaining += hypot((next.latitude - previous.latitude) * 111200, (next.longitude - previous.longitude) * 111200 * cos(previous.latitude * M_PI / 180));
                previous = next;
            }
            for (NSUInteger index = (NSUInteger)fix.currentLinkIndex + 1; index < current.links.count; ++index) remaining += current.links[index].length;
            meters = lround(remaining);
        }
    }
    state.maneuverTypeName = turn == AMapNaviIconTypeArrivedDestination ? @"arrive" : (turn < turns.count ? turns[turn] : @"unknown");
    state.hasNextManeuver = !arrived && meters >= 0 && (current || sameSegment);
    state.maneuverID = MAX(0,segmentIndex) + 1;
    state.distanceToManeuverM = MAX(0,meters);
    if (NSDate.timeIntervalSinceReferenceDate - self.distanceLogTime > 3) {
        self.distanceLogTime = NSDate.timeIntervalSinceReferenceDate;
        NSLog(@"[MotoDemo] junction valid=%d sdk=%ld outgoing=%ld icon=%lu", state.hasNextManeuver,(long)(self.info ? self.info.segmentRemainDistance : -1),(long)meters,(unsigned long)turn);
    }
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
    NSMapTable *speedByPoint = [NSMapTable strongToStrongObjectsMapTable];
    void (^mark)(AMapNaviPoint *,uint8_t,NSInteger) = ^(AMapNaviPoint *coordinate,uint8_t flag,NSInteger speed) {
        if (!coordinate) return;
        double minimum = 20 * 20;
        double fraction = 0;
        double eastScale = 111200 * cos(coordinate.latitude * M_PI / 180);
        NSInteger nearest = -1;
        for (NSUInteger index = 1; index < points.count; ++index) {
            MotoNavPointValue *point = points[index];
            MotoNavPointValue *previous = points[index - 1];
            double north = (previous.latitudeDeg - coordinate.latitude) * 111200;
            double east = (previous.longitudeDeg - coordinate.longitude) * eastScale;
            double dy = (point.latitudeDeg - previous.latitudeDeg) * 111200;
            double dx = (point.longitudeDeg - previous.longitudeDeg) * eastScale;
            double lengthSquared = dx*dx + dy*dy;
            if (lengthSquared < .01) continue;
            double along = -(north*dy + east*dx) / lengthSquared;
            if ((index == 1 && along < 0) || (index+1 == points.count && along > 1)) continue;
            along = MAX(0, MIN(1, along));
            north += dy*along;
            east += dx*along;
            double squared = north*north + east*east;
            if (squared < minimum) { minimum = squared; nearest = index; fraction = along; }
        }
        if (nearest < 0) return;
        if (fraction <= .01 && nearest > 1) nearest--;
        else if (fraction > .01 && fraction < .99) {
            MotoNavPointValue *first = points[nearest-1], *last = points[nearest];
            MotoNavPointValue *pin = [MotoNavPointValue new];
            pin.latitudeDeg = first.latitudeDeg + fraction*(last.latitudeDeg-first.latitudeDeg);
            pin.longitudeDeg = first.longitudeDeg + fraction*(last.longitudeDeg-first.longitudeDeg);
            uint8_t status = ((const uint8_t *)hints.bytes)[3 + nearest] & 7;
            [points insertObject:pin atIndex:nearest];
            [hints replaceBytesInRange:NSMakeRange(3+nearest,0) withBytes:&status length:1];
            if (points.count > 24) { [points removeLastObject]; hints.length--; }
        }
        uint8_t *slot = (uint8_t *)hints.mutableBytes + 3 + nearest;
        if (flag == 16) *slot |= flag;
        else {
            NSNumber *existingLimit = [speedByPoint objectForKey:points[nearest]];
            if ((speed <= 0 || speed > 255) && existingLimit.unsignedCharValue > 0) return;
            *slot = (*slot & 23) | flag;
            [speedByPoint setObject:@(speed > 0 && speed <= 255 ? speed : 0) forKey:points[nearest]];
        }
    };
    for (AMapNaviPoint *signal in route.routeTrafficLights) mark(signal,16,0);
    void (^markCamera)(AMapNaviCameraInfo *) = ^(AMapNaviCameraInfo *camera) {
        NSUInteger kind = camera.cameraType <= 11 ? (NSUInteger)camera.cameraType + 2 : 1;
        mark(camera.coordinate, ((kind & 1) << 3) | ((kind >> 1) << 5),camera.cameraSpeed);
    };
    for (AMapNaviCameraInfo *camera in route.routeCameras) markCamera(camera);
    for (AMapNaviCameraInfo *camera in self.cameras) markCamera(camera);
    state.routeViewPoints = points;
    for (NSUInteger index = 1; index < points.count; ++index) {
        NSNumber *speed = [speedByPoint objectForKey:points[index]];
        if (speed.unsignedCharValue) {
            ((uint8_t *)hints.mutableBytes)[0] |= 0x80;
            uint8_t detail[] = {(uint8_t)index,speed.unsignedCharValue};
            [hints appendBytes:detail length:sizeof(detail)];
            break;
        }
    }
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
    self.planner.delegate = nil;
    self.planner = nil;
    self.ended = nil;
    self.manager.delegate = nil;
    [self.manager removeDataRepresentative:self];
    [self.manager stopNavi];
    self.manager = nil;
    self.report = nil;
    self.publish = nil;
    self.location = nil;
    self.info = nil;
    self.cameras = nil;
    self.simulatorRunning = NO;
    self.facility = nil;
    self.lanes = nil;
    [AMapNaviDriveManager destroyInstance];
}
@end
#else
@implementation AMapDriveProbe
+ (BOOL)hasConfiguration { return NO; }
- (void)plan:(void (^)(MotoNavCoreSnapshot *))publish ended:(void (^)(void))ended failure:(void (^)(NSString *))failure {
    failure(@"此版本未启用高德导航");
}
- (void)start:(void (^)(MotoNavCoreSnapshot *))publish failure:(void (^)(NSString *))failure {
    failure(@"此版本未启用高德导航");
}
- (void)stop {}
@end
#endif
