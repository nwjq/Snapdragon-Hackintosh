# 宏碁 SFA14-11 實機基準

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 機器上實測，內建 NVMe 可啟動 macOS 27.3（26C62）。保留 Adreno 加速，採用 GOP 時序和 sRGB，修正了只有游標可見時的主畫面每列位元組數。透過 USB 集線器連接的 ESP32 鍵盤和滑鼠可操作桌面。WCN7850 連上 5 GHz 後，IPv4 和 IPv6 的 HTTPS 測試均回傳 200。重新開機登入後自動重新連線。內建鍵盤與觸控板的可靠性、睡眠喚醒和漫遊仍待驗證。

## 啟動與回復

[UniXNU 選單](../../config/acer-sfa14-11.toml)預設第四項使用 `Payloads/acer.macho`。第三項使用原有的 `Payloads/kc-x1e.macho` 及配套檔案，保留無 Wi-Fi 的桌面。兩個入口都暫時略過會卡住的 UserAccountUpdater，仍需正常登入。升級前應重新檢查此設定。選單包含放寬系統保護的實驗性啟動參數，僅供測試機使用。

## 在 macOS 上重建

沿用已備妥的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 核心和區段配置，以及對應 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和儲存庫修補檔，準備步驟見 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。會重用已產生的驅動程式目的檔。

將 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 設為絕對路徑，分別指向 DroidVM、本機設定、含宏碁子目錄的 Qualcomm 韌體目錄和含 amss.bin、m3.bin、board-2.bin 的無線韌體目錄。磁碟寫入僅適用於已核對的 APFS 和 iSC 分割區邊界。

執行 `bash tools/acer-sfa14-11/build.sh`。指令碼驗證顯示驅動程式和啟動檔案，產生 `build/acer-sfa14-11/Payloads/acer.macho` 及 .adt、.trustcache、.gpuaddon。它不會部署檔案或產生第三項的回復套件。首次連線依賴系統內已安裝的 supplicant 服務。機器識別資料、韌體、系統檔案和連線憑證均保留在 Git 之外。
