// The chip's side of Thread for the care round (hub_care.h ThreadChip): OpenThread's calls only, under its lock. An
// `if` here looks at OpenThread's own answers, never at what a controller said. Every decision is in hub_care.h,
// which the tests run on the Mac with a fake of this. Part of hub.cpp.
#pragma once
#include <esp_netif.h>
#include <esp_openthread.h>
#include <esp_openthread_lock.h>
#include <esp_openthread_netif_glue.h>
#include <openthread/dataset.h>
#include <openthread/link.h>
#include <openthread/thread.h>
#include <openthread/thread_ftd.h>
#include "hub_care.h"

struct EspThreadChip : ThreadChip {
  ThreadLook look() override {
    ThreadLook t;
    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *ot = esp_openthread_get_instance();
    t.role = otThreadGetDeviceRole(ot);
    t.channel = otLinkGetChannel(ot);
    otChildInfo ci;
    for (uint16_t i = 0; i < otThreadGetMaxAllowedChildren(ot); i++) if (otThreadGetChildInfoByIndex(ot, i, &ci) == OT_ERROR_NONE) {
      ThreadChild k;
      k.rloc16 = ci.mRloc16;
      memcpy(k.ext, ci.mExtAddress.m8, 8);
      k.age = ci.mAge; k.timeout = ci.mTimeout;
      k.rxOn = ci.mRxOnWhenIdle; k.restoring = ci.mIsStateRestoring;
      k.avgRssi = ci.mAverageRssi; k.lqiIn = ci.mLinkQualityIn;
      t.kids.push_back(k);
    }
    esp_openthread_lock_release();
    t.scope = esp_netif_get_netif_impl_index(esp_openthread_get_netif());
    return t;
  }
  bool dataset(std::vector<uint8_t> &tlvs) override {
    otOperationalDatasetTlvs d;
    esp_openthread_lock_acquire(portMAX_DELAY);
    bool ok = otDatasetGetActiveTlvs(esp_openthread_get_instance(), &d) == OT_ERROR_NONE;
    esp_openthread_lock_release();
    if (ok) tlvs.assign(d.mTlvs, d.mTlvs + d.mLength);
    return ok;
  }
};
static ThreadChip &threadChip() { static EspThreadChip c; return c; }
