#import <Foundation/Foundation.h>
#import "MotoNavCoreBridge.h"

NS_ASSUME_NONNULL_BEGIN
@interface AMapDriveProbe : NSObject
+ (BOOL)hasConfiguration;
@property(nonatomic, copy) NSString *page;
- (void)plan:(void (^)(MotoNavCoreSnapshot *snapshot))publish ended:(void (^)(void))ended failure:(void (^)(NSString *message))failure;
- (void)start:(void (^)(MotoNavCoreSnapshot *snapshot))publish failure:(void (^)(NSString *message))failure;
- (void)stop;
@end
NS_ASSUME_NONNULL_END
