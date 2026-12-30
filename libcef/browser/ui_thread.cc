// Copyright 2020 The Chromium Embedded Framework Authors.
// Portions copyright 2014 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cef/libcef/browser/ui_thread.h"

#include "base/at_exit.h"
#include "base/logging.h"
#include "base/notreached.h"
#include "cef/libcef/browser/main_runner.h"
#include "cef/libcef/browser/thread_util.h"
#include "content/browser/scheduler/browser_task_executor.h"

#if BUILDFLAG(IS_LINUX)
#if defined(USE_GLIB)
#include <glib.h>

#include "base/message_loop/message_pump_glib.h"
#endif
#include "ui/base/buildflags.h"
#include "ui/base/ozone_buildflags.h"
#if BUILDFLAG(SUPPORTS_OZONE_WAYLAND)
#include "ui/ozone/platform/wayland/ozone_platform_wayland.h"
#endif
#if BUILDFLAG(SUPPORTS_OZONE_X11)
#include "ui/ozone/platform/x11/ozone_platform_x11.h"
#endif
#endif

#if BUILDFLAG(IS_WIN)
#include <Objbase.h>
#endif

CefUIThread::CefUIThread(CefMainRunner* runner,
                         base::OnceClosure setup_callback,
                         bool ui_thread_owns_glib_context)
    : runner_(runner),
      setup_callback_(std::move(setup_callback))
#if BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
      ,
      request_default_main_context_(ui_thread_owns_glib_context)
#endif
{
}

CefUIThread::~CefUIThread() {
  Stop();
}

void CefUIThread::Start() {
  base::AutoLock lock(thread_lock_);
  bool success = base::PlatformThread::CreateWithType(
      0, this, &thread_, base::ThreadType::kDefault);
  if (!success) {
    LOG(FATAL) << "failed to UI create thread";
  }
}

void CefUIThread::Stop() {
  base::AutoLock lock(thread_lock_);

  if (!stopping_) {
    stopping_ = true;
    CEF_POST_TASK(CEF_UIT, base::BindOnce(&CefMainRunner::QuitMessageLoop,
                                          base::Unretained(runner_)));
  }

  // Can't join if the |thread_| is either already gone or is non-joinable.
  if (thread_.is_null()) {
    return;
  }

  base::PlatformThread::Join(thread_);
  thread_ = base::PlatformThreadHandle();

  stopping_ = false;
}

bool CefUIThread::WaitUntilThreadStarted() const {
  DCHECK(owning_sequence_checker_.CalledOnValidSequence());
  start_event_.Wait();
  return true;
}

int CefUIThread::InitializeBrowserRunner(
    content::MainFunctionParams main_function_params) {
#if BUILDFLAG(IS_LINUX)
  // Disable creation of GtkUi (interface to GTK desktop features) so the
  // LinuxUi factory does not initialize GTK on the wrong thread (falling back
  // to FallbackLinuxUi). Chromium's GTK implementation doesn't use GDK threads,
  // so GtkUi can only be used with multi-threaded-message-loop when this thread
  // owns the default GLib main context and dispatches GTK sources here.
  // Light/dark theme changes will still be detected via DarkModeManagerLinux.
  if (!owns_default_main_context_) {
#if BUILDFLAG(SUPPORTS_OZONE_WAYLAND)
    ui::SetMultiThreadedMessageLoopWayland();
#endif
#if BUILDFLAG(SUPPORTS_OZONE_X11)
    ui::SetMultiThreadedMessageLoopX11();
#endif
  }
#endif

  // Use our own browser process runner.
  browser_runner_ = content::BrowserMainRunner::Create();

  // Initialize browser process state. Uses the current thread's message loop.
  return browser_runner_->Initialize(std::move(main_function_params));
}

void CefUIThread::ThreadMain() {
  base::PlatformThread::SetName("CefUIThread");

#if BUILDFLAG(IS_WIN)
  // Initializes the COM library on the current thread.
  CoInitialize(nullptr);
#endif

#if BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
  MaybeAcquireDefaultMainContext();
#endif

  start_event_.Signal();

  std::move(setup_callback_).Run();

  runner_->RunMessageLoop();

  // Stop may be called before InitializeBrowserRunner if
  // content::ContentMainRun was not successful (for example, due to process
  // singleton relaunch).
  if (browser_runner_) {
    browser_runner_->Shutdown();
    browser_runner_.reset();
  }

  // This will be a no-op if there is no BrowserTaskExecutor.
  content::BrowserTaskExecutor::Shutdown();

  if (!shutdown_callback_.is_null()) {
    std::move(shutdown_callback_).Run();
  }

  // Run exit callbacks on the UI thread to avoid sequence check failures.
  base::AtExitManager::ProcessCallbacksNow();

#if BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
  MaybeReleaseDefaultMainContext();
#endif

#if BUILDFLAG(IS_WIN)
  // Closes the COM library on the current thread. CoInitialize must
  // be balanced by a corresponding call to CoUninitialize.
  CoUninitialize();
#endif
}

#if BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
void CefUIThread::MaybeAcquireDefaultMainContext() {
  if (!request_default_main_context_) {
    return;
  }

#if BUILDFLAG(USE_GTK)
  // Fails if another thread holds ownership of the default context at
  // UI-thread startup. Note that this does not detect an embedder that enters
  // a loop on the default context (for example, QApplication::exec() or
  // g_main_loop_run()) or calls GTK after CefInitialize() returns.
  if (!g_main_context_acquire(g_main_context_default())) {
    LOG(ERROR) << "The default GLib main context is owned by another thread; "
                  "GTK features (including GTK-based IME on X11) will not be "
                  "available.";
    return;
  }

  owns_default_main_context_ = true;
  base::MessagePumpGlib::SetUseDefaultContextOnCurrentThread(true);
#else
  NOTREACHED() << "Validated in CefContext::Initialize()";
#endif
}

void CefUIThread::MaybeReleaseDefaultMainContext() {
  if (owns_default_main_context_) {
    base::MessagePumpGlib::SetUseDefaultContextOnCurrentThread(false);
    g_main_context_release(g_main_context_default());
    owns_default_main_context_ = false;
  }
}
#endif  // BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
