// SPDX-License-Identifier: GPL-3.0-or-later

// Opt-in connectivity diagnostic, not an Apple Account authentication client.
// Run on a booted guest with its network services available. No requests on boot.
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

@interface PublicSiteProbeDelegate : NSObject <NSURLSessionTaskDelegate>
@end
@implementation PublicSiteProbeDelegate
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
    newRequest:(NSURLRequest *)request
    completionHandler:(void (^)(NSURLRequest *))completionHandler {
  completionHandler(nil);
}
- (void)URLSession:(NSURLSession *)session
    didReceiveChallenge:(NSURLAuthenticationChallenge *)challenge
    completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))completionHandler {
  // Leave server certificate validation to the system. Never supply credentials.
  BOOL trust = [challenge.protectionSpace.authenticationMethod
      isEqualToString:NSURLAuthenticationMethodServerTrust];
  completionHandler(trust ? NSURLSessionAuthChallengePerformDefaultHandling :
                            NSURLSessionAuthChallengeCancelAuthenticationChallenge, nil);
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task
    didReceiveChallenge:(NSURLAuthenticationChallenge *)challenge
    completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential *))completionHandler {
  [self URLSession:session didReceiveChallenge:challenge completionHandler:completionHandler];
}
@end

static double uptime(void) {
  return NSProcessInfo.processInfo.systemUptime;
}

static void reportInterface(void) {
  struct ifaddrs *list = NULL;
  if (getifaddrs(&list)) {
    puts("en0 status=unavailable");
    return;
  }
  BOOL v4 = NO, v6 = NO;
  for (struct ifaddrs *i = list; i; i = i->ifa_next) {
    if (!i->ifa_name || strcmp(i->ifa_name, "en0") || !i->ifa_addr ||
        !(i->ifa_flags & IFF_UP)) continue;
    v4 |= i->ifa_addr->sa_family == AF_INET;
    v6 |= i->ifa_addr->sa_family == AF_INET6;
  }
  freeifaddrs(list);
  printf("en0 ipv4_present=%d ipv6_present=%d\n", v4, v6);
}

// Return -1 for deadline expiry (the process exits rather than leaving a
// resolver worker behind and starting further probes).
static int probe(NSString *host) {
  double start = uptime();
  dispatch_semaphore_t dnsDone = dispatch_semaphore_create(0);
  __block int dnsError = EAI_FAIL;
  __block BOOL ipv4 = NO, ipv6 = NO;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
    @autoreleasepool {
      struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
      struct addrinfo *list = NULL;
      dnsError = getaddrinfo(host.UTF8String, NULL, &hints, &list);
      if (!dnsError) {
        for (struct addrinfo *i = list; i; i = i->ai_next) {
          ipv4 |= i->ai_family == AF_INET;
          ipv6 |= i->ai_family == AF_INET6;
        }
      }
      if (list) freeaddrinfo(list);
      dispatch_semaphore_signal(dnsDone);
    }
  });
  if (dispatch_semaphore_wait(dnsDone, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC))) {
    printf("%s dns=timeout\n", host.UTF8String);
    return -1;
  }
  printf("%s dns_code=%d ipv4=%d ipv6=%d dns_ms=%.0f\n", host.UTF8String,
         dnsError, ipv4, ipv6, (uptime() - start) * 1000);
  if (dnsError || (!ipv4 && !ipv6)) return 1;

  NSURLSessionConfiguration *config = NSURLSessionConfiguration.ephemeralSessionConfiguration;
  config.HTTPCookieStorage = nil;
  config.HTTPShouldSetCookies = NO;
  config.URLCredentialStorage = nil;
  config.URLCache = nil;
  config.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
  config.timeoutIntervalForRequest = 8;
  config.timeoutIntervalForResource = 10;

  NSURLSession *session = [NSURLSession sessionWithConfiguration:config
      delegate:[PublicSiteProbeDelegate new] delegateQueue:nil];
  NSURLComponents *url = [NSURLComponents new];
  url.scheme = @"https";
  url.host = host;
  url.path = @"/";
  NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:url.URL];
  request.HTTPMethod = @"HEAD";
  [request setValue:@"iDroid-network-diagnostic" forHTTPHeaderField:@"User-Agent"];
  dispatch_semaphore_t httpDone = dispatch_semaphore_create(0);
  __block NSInteger status = 0;
  __block NSInteger errorCode = 0;
  __block BOOL failed = NO, urlError = NO;
  start = uptime();
  NSURLSessionDataTask *task = [session dataTaskWithRequest:request
      completionHandler:^(NSData *data, NSURLResponse *response, NSError *error) {
    if ([response isKindOfClass:NSHTTPURLResponse.class])
      status = ((NSHTTPURLResponse *)response).statusCode;
    failed = error != nil;
    urlError = [error.domain isEqualToString:NSURLErrorDomain];
    errorCode = error.code;
    dispatch_semaphore_signal(httpDone);
  }];
  [task resume];
  [session finishTasksAndInvalidate];
  if (dispatch_semaphore_wait(httpDone, dispatch_time(DISPATCH_TIME_NOW, 12 * NSEC_PER_SEC))) {
    [session invalidateAndCancel];
    printf("%s https=timeout\n", host.UTF8String);
    return -1;
  }
  // HTTP 3xx/4xx/5xx can show connectivity, not authorization. No redirect is followed.
  printf("%s https=%s http_status=%ld error_kind=%s error_code=%ld https_ms=%.0f\n",
         host.UTF8String, !failed && status >= 100 && status <= 599 ? "response" : "failed",
         (long)status, !failed ? "none" : urlError ? "url" : "other", (long)errorCode,
         (uptime() - start) * 1000);
  return failed || status < 100 || status > 599;
}

int main(int argc, char **argv) {
  @autoreleasepool {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc != 2 || strcmp(argv[1], "--check-public-endpoints")) {
      fputs("Usage: apple_service_network --check-public-endpoints\n"
            "Makes unauthenticated DNS and HTTPS requests to example.com, "
            "apps.apple.com and account.apple.com.\n", stderr);
      return 2;
    }
    reportInterface();
    int failed = 0;
    for (NSString *host in @[@"example.com", @"apps.apple.com", @"account.apple.com"]) {
      int result = probe(host);
      if (result < 0) return 1;
      failed |= result;
    }
    puts(failed ? "PUBLIC_CONNECTIVITY_INCOMPLETE" :
                  "PUBLIC_CONNECTIVITY_OK (not an authentication or download test)");
    return failed;
  }
}
