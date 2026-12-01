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
    AMapNaviPoint *start = [AMapNaviPoint locationWithLatitude:36.6747732 longitude:117.1280560];
    AMapNaviPoint *end = [AMapNaviPoint locationWithLatitude:36.6633347 longitude:117.1265395];
    if (![self.manager calculateDriveRouteWithStartPoints:@[start] endPoints:@[end] wayPoints:nil drivingStrategy:AMapNaviDrivingStrategySingleDefault]) {
        report(@"SDK 未接受算路请求");
    }
}
- (void)driveManager:(AMapNaviDriveManager *)manager onCalculateRouteSuccessWithType:(AMapNaviRoutePlanType)type {
    if (manager != self.manager || !self.report) return;
    BOOL started = [manager startEmulatorNavi];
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
    NSMutableArray *points = [NSMutableArray array];
    void (^append)(AMapNaviPoint *) = ^(AMapNaviPoint *coord) {
        MotoNavPointValue *last = points.lastObject;
        if (last && last.latitudeDeg == coord.latitude && last.longitudeDeg == coord.longitude) return;
        MotoNavPointValue *point = [MotoNavPointValue new];
        point.latitudeDeg = coord.latitude;
        point.longitudeDeg = coord.longitude;
        [points addObject:point];
    };
    append(fix.coordinate);
    NSUInteger segment = MAX(0,fix.currentSegmentIndex), link = MAX(0,fix.currentLinkIndex), point = MAX(0,fix.currentPointIndex)+1;
    for (; segment < route.routeSegments.count && points.count < 24; ++segment, link = 0) {
        NSArray<AMapNaviLink *> *links = route.routeSegments[segment].links;
        for (; link < links.count && points.count < 24; ++link, point = 0) {
            NSArray<AMapNaviPoint *> *coords = links[link].coordinates;
            for (; point < coords.count && points.count < 24; ++point) append(coords[point]);
        }
    }
    state.routeViewPoints = points;
    state.hasRouteView = points.count >= 2;
    self.publish(state);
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
    [AMapNaviDriveManager destroyInstance];
}
@end
#endif
