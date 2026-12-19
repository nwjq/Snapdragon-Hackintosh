# 宏碁 SFA14-11 實機基準

2026-12-19 在一台 X1E-78-100、32 GB、1 TB 機器上實測，內建 NVMe 可啟動 macOS 27.3（26C62）。保留 Adreno 加速，採用 GOP 時序和 sRGB，修正了只有游標可見時的主畫面每列位元組數。透過 USB 集線器連接的 ESP32 鍵盤和滑鼠可操作桌面。WCN7850 連上 5 GHz 後，IPv4 和 IPv6 的 HTTPS 測試均回傳 200。重新開機登入後自動重新連線。內建鍵盤與觸控板的可靠性、睡眠喚醒和漫遊仍待驗證。

## 獨立維護目標

[宏碁版](https://github.com/nwjq/Snapdragon-Hackintosh)以 SFA14-11 能獨立日常使用為目標。開發分支為 `acer/sfa14-11`，實機基準為 `7e496e6`。允許長期保留機型差異。按需選取上游修正，逐項驗證，無需保持版本一致或將全部修改合併回上游。

以下是驗收目標，尚未全部通過。

1. **內建輸入**。拔除外接鍵盤和滑鼠後分別驗證冷開機和重新啟動。分開記錄 GRUB 選單按鍵、Ubuntu 輸入、macOS 登入和桌面。測試大小寫鎖定、連續打字、觸控板點按與捲動。上游 `1c3b228` 的鎖定順序修正只涉及 macOS 驅動程式，無法解釋 GRUB 失靈。
2. **日常使用**。核對系統時間和 APFS 可用容量。驗證正常首次登入、Metal 應用程式、亮度、音訊、電池與充電、藍牙、相機、外接顯示器和各 USB 連接埠。分別記錄可用功能和限制。
3. **穩定性與復原**。反覆驗證闔蓋喚醒、無線重新連線和長時間負載。保留可開機的復原選項，驗證升級失敗後能恢復桌面並存取原有資料。

## 啟動與回復

[UniXNU 選單](../../config/acer-sfa14-11.toml)預設第四項使用 `Payloads/acer.macho`。第三項使用原有的 `Payloads/kc-x1e.macho` 及配套檔案，保留無 Wi-Fi 的桌面。兩個入口都暫時略過會卡住的 UserAccountUpdater，仍需正常登入。升級前應重新檢查此設定。選單包含放寬系統保護的實驗性啟動參數，僅供測試機使用。

## 在 macOS 上重建

沿用已備妥的 Xcode、Python 3、DroidVM、refs、legacy DEVELOPMENT 核心和區段配置，以及對應 26C62 的 `build/efi/kc-x1e.macho.trustcache`。Ath12kWifi 使用 `61c3fac` 和儲存庫修補檔，準備步驟見 [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh)。會重用已產生的驅動程式目的檔。

將 `DVM_DIR`、`X1E_MACHINE_ENV`、`X1E_QCOM_FW_DIR`、`X1E_WIFI_FW_DIR` 設為絕對路徑，分別指向 DroidVM、本機設定、含宏碁子目錄的 Qualcomm 韌體目錄和含 amss.bin、m3.bin、board-2.bin 的無線韌體目錄。磁碟寫入僅適用於已核對的 APFS 和 iSC 分割區邊界。

執行 `bash tools/acer-sfa14-11/build.sh`。指令碼驗證顯示驅動程式和啟動檔案，產生 `build/acer-sfa14-11/Payloads/acer.macho` 及 .adt、.trustcache、.gpuaddon。它不會部署檔案或產生第三項的回復套件。首次連線依賴系統內已安裝的 supplicant 服務。機器識別資料、韌體、系統檔案和連線憑證均保留在 Git 之外。
