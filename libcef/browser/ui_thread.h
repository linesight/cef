// Copyright 2020 The Chromium Embedded Framework Authors.
// Portions copyright 2014 The Chromium Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CEF_LIBCEF_BROWSER_UI_THREAD_H_
#define CEF_LIBCEF_BROWSER_UI_THREAD_H_
#pragma once

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/platform_thread.h"
#include "build/build_config.h"
#include "content/public/browser/browser_main_runner.h"
#include "content/public/common/main_function_params.h"

class CefMainRunner;

// Used to run the UI on a separate thread.
class CefUIThread final : public base::PlatformThread::Delegate {
 public:
  CefUIThread(CefMainRunner* runner,
              base::OnceClosure setup_callback,
              bool ui_thread_owns_glib_context);
  ~CefUIThread() override;

  void Start();
  void Stop();

  bool WaitUntilThreadStarted() const;

  int InitializeBrowserRunner(content::MainFunctionParams main_function_params);

  void set_shutdown_callback(base::OnceClosure shutdown_callback) {
    shutdown_callback_ = std::move(shutdown_callback);
  }

 private:
  void ThreadMain() override;

#if BUILDFLAG(IS_LINUX) && defined(USE_GLIB)
  // If requested via CefSettings.ui_thread_owns_glib_context, take ownership
  // of the default GLib main context so that the UI message pump and GTK run
  // on it. Must be called on the UI thread before the UI message pump is
  // created.
  void MaybeAcquireDefaultMainContext();
  void MaybeReleaseDefaultMainContext();
#endif

  const raw_ptr<CefMainRunner> runner_;
  base::OnceClosure setup_callback_;
  base::OnceClosure shutdown_callback_;

#if BUILDFLAG(IS_LINUX)
#if defined(USE_GLIB)
  const bool request_default_main_context_;
#endif
  // True if the UI thread owns the default GLib main context.
  bool owns_default_main_context_ = false;
#endif

  std::unique_ptr<content::BrowserMainRunner> browser_runner_;

  bool stopping_ = false;

  // The thread's handle.
  base::PlatformThreadHandle thread_;
  mutable base::Lock thread_lock_;  // Protects |thread_|.

  mutable base::WaitableEvent start_event_;

  // This class is not thread-safe, use this to verify access from the owning
  // sequence of the Thread.
  base::SequenceChecker owning_sequence_checker_;
};

#endif  // CEF_LIBCEF_BROWSER_UI_THREAD_H_
