#import <Foundation/Foundation.h>
#import "MotoNavCoreBridge.h"

NS_ASSUME_NONNULL_BEGIN
@interface AMapDriveProbe : NSObject
@property(nonatomic, copy) NSString *page;
- (void)start:(void (^)(MotoNavCoreSnapshot *snapshot))publish failure:(void (^)(NSString *message))failure;
- (void)stop;
@end
NS_ASSUME_NONNULL_END
