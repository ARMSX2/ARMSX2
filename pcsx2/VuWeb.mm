// SPDX-FileCopyrightText: 2026 ARMSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "VuWeb.h"

#include "common/Console.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#import <WebKit/WebKit.h>

// The page asks for vu1://app/next, which is answered once there is a message, and sends its answers to vu1://app/done.
@interface VuWebPage : NSObject <WKURLSchemeHandler, WKNavigationDelegate>
{
@public
	NSURL* _folder;
	NSMutableArray<id<WKURLSchemeTask>>* _waiting;
	WKWebView* _view;
#if TARGET_OS_OSX
	NSView* _parent;
#else
	UIView* _parent;
#endif
	bool _awaitingFirstMessage; // the page loaded its translator and has not asked for a message yet
	u32 _connection; // of this page, 0 until it has one
	u32 _failures;
	NSDate* _loaded;
	bool _reloadOnForeground;
#if TARGET_OS_OSX
	NSWindow* _window;
#endif
}
- (void)load;
- (void)failed:(u32)failures;
- (void)answerRequests;
@end

namespace
{
	VuWebPage* s_page; // main thread
	std::mutex s_lock;
	std::condition_variable s_arrived;
	std::deque<NSData*> s_messages, s_answers;
	NSData* s_answer; // VU thread
	std::atomic<u32> s_connection;
	std::atomic<bool> s_owed; // an answer
	u32 s_connections;
	u32 s_sent, s_received, s_numbered; // VU thread: the numbers of the last message and answer, and of their connection
	std::chrono::microseconds s_waited; // VU thread: for the next answer
} // namespace

static void Reply(id<WKURLSchemeTask> task, NSString* type, NSData* body)
{
	[task didReceiveResponse:[[NSHTTPURLResponse alloc] initWithURL:task.request.URL
														 statusCode:body ? 200 : 404
														HTTPVersion:@"HTTP/1.1"
													   headerFields:@{
														   @"Content-Type" : type,
														   @"Content-Length" : @(body.length).stringValue,
														   @"Cache-Control" : @"no-store",
													   }]];
	if (body.length)
		[task didReceiveData:body];
	[task didFinish];
}

static void Lost()
{
	{
		std::lock_guard lock(s_lock);
		s_connection = 0;
	}
	s_arrived.notify_all();
}

@implementation VuWebPage

// In a new web view: a worker that hangs goes only with the old one.
- (void)load
{
	[_view removeFromSuperview];
	[_waiting removeAllObjects];
	_awaitingFirstMessage = false;
	_connection = 0;
	_loaded = [NSDate date];

	WKWebViewConfiguration* const config = [[WKWebViewConfiguration alloc] init];
	config.websiteDataStore = WKWebsiteDataStore.nonPersistentDataStore;
	[config setURLSchemeHandler:self forURLScheme:@"vu1"];
	if (@available(iOS 17, macOS 14, *))
		config.preferences.inactiveSchedulingPolicy = WKInactiveSchedulingPolicyNone;
	_view = [[WKWebView alloc] initWithFrame:CGRectMake(0, 0, 1, 1) configuration:config];
	_view.navigationDelegate = self;
#if TARGET_OS_OSX
	// WebKit gives a page nobody can see a low priority, and with the screen locked that is every page. These settings are
	// private: they are for the macOS runner and are not compiled into the iOS app.
	const SEL occlusion = NSSelectorFromString(@"_setWindowOcclusionDetectionEnabled:");
	if (_window && [_view respondsToSelector:occlusion])
		reinterpret_cast<void (*)(id, SEL, BOOL)>([_view methodForSelector:occlusion])(_view, occlusion, NO);
	// It also lets the page nap once this window, which never draws, has not changed for a while.
	const SEL nap = NSSelectorFromString(@"_setPageVisibilityBasedProcessSuppressionEnabled:");
	if (_window && [config.preferences respondsToSelector:nap])
		reinterpret_cast<void (*)(id, SEL, BOOL)>([config.preferences methodForSelector:nap])(config.preferences, nap, NO);
#else
	_view.userInteractionEnabled = NO;
	_view.accessibilityElementsHidden = YES;
#endif
	[_parent addSubview:_view];
	[_view loadRequest:[NSURLRequest requestWithURL:[NSURL URLWithString:@"vu1://app/page.html"]]];
}

// Reloads the page, a limited number of times: a translator that keeps failing is given up. In the background the system
// may stop or end the page at any time, so there the reload waits.
- (void)failed:(u32)failures
{
	Lost();
#if !TARGET_OS_OSX
	if (UIApplication.sharedApplication.applicationState == UIApplicationStateBackground)
	{
		_reloadOnForeground = true;
		return;
	}
#endif
	_failures += failures;
	if (_failures <= 5)
		[self load];
	else
		VuWeb::Stop();
}

- (void)appWillEnterForeground
{
	if (std::exchange(_reloadOnForeground, false) && s_page == self)
		[self load];
}

- (void)answerRequests
{
	while (_waiting.count)
	{
		NSData* message;
		{
			std::lock_guard lock(s_lock);
			if (s_messages.empty())
				return;
			message = s_messages.front();
			s_messages.pop_front();
		}
		id<WKURLSchemeTask> task = _waiting.firstObject;
		[_waiting removeObjectAtIndex:0];
		Reply(task, @"application/octet-stream", message);
	}
}

- (void)webView:(WKWebView*)view startURLSchemeTask:(id<WKURLSchemeTask>)task
{
	if (view != _view)
		return;
	NSString* const name = task.request.URL.lastPathComponent;
	if ([name isEqualToString:@"next"])
	{
		[_waiting addObject:task];
		if (_awaitingFirstMessage)
		{
			_awaitingFirstMessage = false;
			std::lock_guard lock(s_lock);
			s_messages.clear();
			s_answers.clear();
			s_connection = _connection = ++s_connections;
			Console.WriteLn("VU1 web: connected");
		}
		[self answerRequests];
	}
	else if ([name isEqualToString:@"done"])
	{
		if (NSData* body = task.request.HTTPBody)
		{
			{
				std::lock_guard lock(s_lock);
				s_answers.push_back(body);
			}
			s_arrived.notify_one();
		}
		Reply(task, @"text/plain", [NSData data]);
	}
	else
	{
		NSString* const type = [name hasSuffix:@".html"] ? @"text/html" :
							   [name hasSuffix:@".js"] ? @"text/javascript" :
														  @"application/wasm";
		_awaitingFirstMessage = _awaitingFirstMessage || [name hasSuffix:@".wasm"];
		Reply(task, type, [NSData dataWithContentsOfURL:[_folder URLByAppendingPathComponent:name]]);
	}
}

- (void)webView:(WKWebView*)view stopURLSchemeTask:(id<WKURLSchemeTask>)task
{
	[_waiting removeObjectIdenticalTo:task];
}

- (void)webViewWebContentProcessDidTerminate:(WKWebView*)view
{
	// The system can end it while the app is in the background, or when memory runs out.
	Console.Warning("VU1 web: the page's process ended");
	dispatch_async(dispatch_get_main_queue(), ^{
		if (view == self->_view)
			[self failed:self->_loaded.timeIntervalSinceNow > -60];
	});
}

@end

void VuWeb::Start(void* parent, std::string folder)
{
	Stop();
	VuWebPage* const page = [[VuWebPage alloc] init];
	page->_folder = [NSURL fileURLWithPath:@(folder.c_str()) isDirectory:YES];
	page->_waiting = [NSMutableArray array];
#if TARGET_OS_OSX
	page->_parent = (__bridge NSView*)parent;
	if (!parent)
	{
		page->_window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1)
													styleMask:NSWindowStyleMaskBorderless
													  backing:NSBackingStoreBuffered
														defer:NO];
		page->_window.releasedWhenClosed = NO;
		[page->_window orderFrontRegardless];
		page->_parent = page->_window.contentView;
	}
#else
	page->_parent = (__bridge UIView*)parent;
	[NSNotificationCenter.defaultCenter addObserver:page
										   selector:@selector(appWillEnterForeground)
											   name:UIApplicationWillEnterForegroundNotification
											 object:nil];
#endif
	s_page = page;
	[page load];
}

void VuWeb::Stop()
{
	VuWebPage* const page = s_page;
	s_page = nil;
	Lost();
	if (!page)
		return;
	[page->_view removeFromSuperview];
	page->_view = nil;
	[page->_waiting removeAllObjects];
#if TARGET_OS_OSX
	[page->_window close];
#endif
}

void VuWeb::LetGo()
{
	if (!s_page || !s_connection || !s_owed)
		return;
	Lost();
	s_page->_reloadOnForeground = true;
}

u32 VuWeb::Connection()
{
	return s_connection.load(std::memory_order_acquire);
}

void VuWeb::Disconnect(const char* why, bool hung)
{
	Console.Warning("VU1 web: %s", why);
	const u32 connection = s_numbered;
	Lost();
	s_answer = nil;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (s_page && s_page->_connection == connection)
			[s_page failed:hung ? 5 : 1]; // a hang holds the game up, so it uses up every try but one
	});
}

void VuWeb::Send(u32 mode, const VuWebState* state, const u8* micro, const u32* items, u32 words)
{
	if (const u32 connection = Connection(); s_numbered != connection)
	{
		if (!state) // the new translator knows nothing of what came before
		{
			s_numbered = 0;
			return;
		}
		s_numbered = connection;
		s_sent = s_received = 0;
		s_waited = {};
	}
	const VuWebRequest request = {++s_sent, state != nullptr, mode, words};
	const size_t capacity = sizeof(request) + sizeof(*state) + 0x4000 + words * sizeof(u32);
	NSMutableData* const message = [[NSMutableData alloc] initWithCapacity:capacity];
	[message appendBytes:&request length:sizeof(request)];
	if (state)
	{
		[message appendBytes:state length:sizeof(*state)];
		[message appendBytes:micro length:0x4000];
	}
	[message appendBytes:items length:words * sizeof(u32)];
	{
		std::lock_guard lock(s_lock);
		if (s_connection == s_numbered)
			s_messages.push_back(message);
	}
	s_owed = true;
	dispatch_async(dispatch_get_main_queue(), ^{
		[s_page answerRequests];
	});
}

VuWeb::Answer VuWeb::Receive(std::span<const u8>* answer, bool briefly)
{
	// Reading an NSData's bytes puts it in the autorelease pool, and the VU thread has none of its own: without this one no
	// answer is ever freed.
	@autoreleasepool
	{
		std::unique_lock lock(s_lock);
		const auto find = [] {
			return std::find_if(s_answers.begin(), s_answers.end(), [](NSData* d) {
				return d.length >= sizeof(VuWebReply) && static_cast<const VuWebReply*>(d.bytes)->number == s_received + 1;
			});
		};
		const auto lost = [] { return !s_connection || s_connection != s_numbered; };
		const auto over = [&] { return lost() || find() != s_answers.end(); };
		const std::chrono::microseconds step(briefly ? 500 : 100000);
		while (!s_arrived.wait_for(lock, step, over))
		{
			// Added up from the waits, not read from the clock, which runs on while the app is suspended.
			s_waited += step;
			if (s_waited > std::chrono::seconds(5))
				return Answer::Never;
			if (briefly)
				return Answer::NotYet;
		}
		if (lost())
			return Answer::Lost;
		const auto it = find();
		s_answer = *it;
		s_answers.erase(it);
		s_received++;
		s_owed = s_received != s_sent;
		s_waited = {};
		*answer = {static_cast<const u8*>(s_answer.bytes), s_answer.length};
		return Answer::Here;
	}
}

// Only for the macOS runner, not in the iOS app.
#if TARGET_OS_OSX
int VuWeb::RunWithPage(std::string folder, std::function<int()> work)
{
	[NSApplication.sharedApplication setActivationPolicy:NSApplicationActivationPolicyAccessory];
	[NSApp finishLaunching];
	Start(nullptr, std::move(folder));
	int result = 0;
	std::thread thread([&] {
		for (int i = 0; i < 100 && !Connection(); i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if (!Connection())
			Console.Error("VU1 web: the page did not come up");
		result = work();
		dispatch_async(dispatch_get_main_queue(), ^{
			[NSApp stop:nil];
			// stop: takes effect after the next event.
			[NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined
												location:NSZeroPoint
										   modifierFlags:0
											   timestamp:0
											windowNumber:0
												 context:nil
												 subtype:0
												   data1:0
												   data2:0]
					 atStart:YES];
		});
	});
	[NSApp run];
	thread.join();
	Stop();
	return result;
}
#endif
