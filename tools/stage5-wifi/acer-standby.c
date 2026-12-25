// SPDX-License-Identifier: GPL-2.0-only
// Compiled with nw_mainline.c. Only the Ath12kWifi worker may call this.
// The Acer keeps PCIe and RAM powered in s2idle. Tell the radio to stop
// queuing traffic for a host which will not service the rings during sleep.
#include "ath12k-src/mac.h"
#include "ath12k-src/pci.h"
#include "ath12k-src/mhi.h"
#include "cfg80211/rdev-ops.h"

// The radio's WoW acknowledgement does not suspend the PCIe transport.
// Use the driver's confirmed state bit, as both MHI helpers return void.
static int acer_mhi_pm(struct ath12k_base *ab, bool enter)
{
    struct ath12k_pci *pci = ath12k_pci_priv(ab);
    struct mhi_controller *mhi = pci->mhi_ctrl;
    if (!mhi || !test_bit(ATH12K_MHI_POWER_ON, &pci->mhi_state))
        return 0; // Keep the previous WoW handshake if MHI is unavailable.
    if (enter == !!test_bit(ATH12K_MHI_SUSPEND, &pci->mhi_state))
        return 0;

    // Startup allows 90 seconds. Sleep allows 350 ms including the radio
    // acknowledgement (200 ms) and up to two waits for MHI state changes.
    unsigned timeout = mhi->timeout_ms;
    mhi->timeout_ms = 55;
    if (enter)
        ath12k_mhi_suspend(pci);
    else
        ath12k_mhi_resume(pci);
    mhi->timeout_ms = timeout;

    // A busy transport can stay awake. Do not send host wake over M3.
    return !enter && test_bit(ATH12K_MHI_SUSPEND, &pci->mhi_state) ? -EIO : 0;
}

static int acer_host_awake(struct ath12k *ar)
{
    struct completion *reply = &ar->ab->wow.wakeup_completed;
    reinit_completion(reply);
    int rc = ath12k_wmi_wow_host_wakeup_ind(ar);
    if (rc) return rc;
    return wait_for_completion_timeout(reply, 250) ? 0 : -ETIMEDOUT;
}

static int acer_radio_sleep(struct ath12k *ar)
{
    struct ath12k_base *ab = ar->ab;
    clear_bit(ATH12K_FLAG_HTC_SUSPEND_COMPLETE, &ab->dev_flags);
    reinit_completion(&ab->htc_suspend);
    int rc = ath12k_wmi_wow_enable(ar);
    if (rc) return rc;
    if (!wait_for_completion_timeout(&ab->htc_suspend, 200)) {
        // A late acknowledgement must not leave the running host paused.
        acer_host_awake(ar);
        return -ETIMEDOUT;
    }
    return test_bit(ATH12K_FLAG_HTC_SUSPEND_COMPLETE, &ab->dev_flags) ? 0 : -EAGAIN;
}

// About two seconds after the last frame the WCN7850 stops waiting for the group frames which follow a beacon. It still
// takes every beacon, but loses 60 to 80 % of the broadcasts on a quiet network. A null frame per second keeps it from
// getting there. The radio sends it on its own, the host stays asleep.
static int acer_station_keepalive(struct ath12k_link_vif *vif)
{
    return ath12k_mac_vif_set_keepalive(vif, WMI_STA_KEEPALIVE_METHOD_NULL_FRAME,
                                        vif->ahvif->ps ? 1 : WMI_STA_KEEPALIVE_INTERVAL_DISABLE);
}

static bool acer_radio_ready(struct ath12k *ar)
{
    return ar->ah->state == ATH12K_HW_STATE_ON &&
           !test_bit(ATH12K_FLAG_CRASH_FLUSH, &ar->ab->dev_flags) &&
           !test_bit(ATH12K_FLAG_RECOVERY, &ar->ab->dev_flags);
}

static int acer_station_pm(struct ath12k *ar, int enter)
{
    struct ath12k_base *ab = ar->ab;
    if (!ab->hw_params->supports_suspend ||
        !test_bit(WMI_TLV_SERVICE_WOW, ab->wmi_ab.svc_map))
        return -EOPNOTSUPP;
    if (!acer_radio_ready(ar)) return -ENETDOWN;

    struct ath12k_link_vif *vif;
    int rc;
    if (enter) {
        struct ath12k_link_vif *station = NULL;
        list_for_each_entry(vif, &ar->arvifs, list) {
            if (!vif->is_up) continue;
            if (vif->ahvif->vdev_type != WMI_VDEV_TYPE_STA || station) return -EBUSY;
            station = vif;
        }
        if (!station || ar->scan.state != ATH12K_SCAN_IDLE ||
            atomic_read(&ar->dp.num_tx_pending) || atomic_read(&ar->num_pending_mgmt_tx))
            return -EBUSY;
        rc = ath12k_mac_vif_set_keepalive(station, WMI_STA_KEEPALIVE_METHOD_NULL_FRAME,
                                         WMI_STA_KEEPALIVE_INTERVAL_DEFAULT);
        if (rc) return rc;
        rc = acer_radio_sleep(ar);
        if (!rc) return acer_mhi_pm(ab, true);
    } else {
        rc = acer_mhi_pm(ab, false);
        if (rc) return rc;
        rc = acer_host_awake(ar);
    }
    // Waiting pumps transport work, including disconnects. Walk the live
    // list again instead of keeping a link pointer across the wait.
    if (!acer_radio_ready(ar)) return -ENETDOWN;
    list_for_each_entry(vif, &ar->arvifs, list) {
        if (!vif->is_up || vif->ahvif->vdev_type != WMI_VDEV_TYPE_STA) continue;
        int back = acer_station_keepalive(vif);
        if (!rc) rc = back;
    }
    return rc;
}

int nw_acer_wifi_standby(int enter)
{
    struct net_device *dev = nw_cfg80211_primary();
    if (!dev || !dev->ieee80211_ptr) return -ENODEV;
    struct wiphy *phy = dev->ieee80211_ptr->wiphy;
    struct ieee80211_hw *hw = wiphy_to_ieee80211_hw(phy);
    if (!hw || !hw->priv) return -ENODEV;
    if (enter) {
        lx_shared_spin_lock(&boundary_lock);
        bool busy = stopping || !radio.enabled || radio.pending || teardown_active ||
                    status.state != NW_STA_UP || scan_waiting || join_waiting ||
                    ui.operation || tx_count || p2p_roc.state != NW_ROC_IDLE;
        lx_shared_spin_unlock(&boundary_lock);
        if (busy || READ_ONCE(wiphy_to_rdev(phy)->scan_req)) return -EBUSY;
    }
    wiphy_lock(phy);
    struct ath12k *ar = ath12k_ah_to_ar(hw->priv, 0);
    int rc = ar ? acer_station_pm(ar, enter) : -ENODEV;
    wiphy_unlock(phy);
    return rc;
}

// Let the radio doze between beacons while the link is quiet. Linux distributions build with
// CONFIG_CFG80211_DEFAULT_PS, this stack does not. And mac80211 reports the change through vif_cfg_changed, where ath12k
// does not look at BSS_CHANGED_PS, so its own handler never runs. Tell the firmware here, with the values of that handler.
int nw_acer_wifi_power_save(int on)
{
    struct net_device *dev = nw_cfg80211_primary();
    if (!dev || !dev->ieee80211_ptr) return -ENODEV;
    struct wireless_dev *wdev = dev->ieee80211_ptr;
    struct cfg80211_registered_device *rdev = wiphy_to_rdev(wdev->wiphy);
    struct ieee80211_hw *hw = wiphy_to_ieee80211_hw(wdev->wiphy);
    if (!rdev->ops->set_power_mgmt || !hw || !hw->priv) return -EOPNOTSUPP;
    wiphy_lock(wdev->wiphy);
    int rc = rdev_set_power_mgmt(rdev, dev, on, wdev->ps_timeout);
    if (!rc) wdev->ps = on;
    struct ath12k *ar = ath12k_ah_to_ar(hw->priv, 0);
    int stations = 0;
    if (ar && acer_radio_ready(ar) && ar->ab->hw_params->supports_sta_ps) {
        struct ath12k_link_vif *vif;
        list_for_each_entry(vif, &ar->arvifs, list) {
            if (!vif->is_up || vif->ahvif->vdev_type != WMI_VDEV_TYPE_STA ||
                vif->ahvif->vdev_subtype != WMI_VDEV_SUBTYPE_NONE) continue;
            if (on) rc = ath12k_wmi_set_sta_ps_param(ar, vif->vdev_id, WMI_STA_PS_PARAM_INACTIVITY_TIME, 100);
            if (!rc) rc = ath12k_wmi_pdev_set_ps_mode(ar, vif->vdev_id,
                                                     on ? WMI_STA_PS_MODE_ENABLED : WMI_STA_PS_MODE_DISABLED);
            if (rc) break;
            vif->ahvif->ps = on;
            rc = acer_station_keepalive(vif);
            if (rc) break;
            ++stations;
        }
    }
    wiphy_unlock(wdev->wiphy);
    return rc ? rc : stations;
}
