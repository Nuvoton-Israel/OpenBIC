# OBMF 測試 SOP（給第一次用的人）

這份文件教你三件事，照著做就好，不用懂原理：

1. 編譯 SMC1 / SMC2 韌體，並做成 PLDM 韌體包
2. 檢查 BMC 上所有 OBMF channel 是不是都正常
3. 透過 PLDM 更新 SMC 韌體（走 USB、I2C、I3C 三條路），並反覆測試

所有指令都在**你自己的電腦（Linux）**上執行，腳本會自己用 SSH 連到 BMC 做事，
你**不需要**登入 BMC，也**不需要**手動複製檔案到 BMC。

---

## 0. 先搞懂接線（只看一次就好）

```
 你的電腦 ──網路──> BMC (NPCM845)  IP 例如 192.168.11.2
                      │
                      │ USB (OBMF + MCTP over USB)
                      ▼
                    SMC1 (NPCM400，OBMF 橋接器)
                      │  CRUART3 ── SMC2 的 console
                      │  I2C1    ── SMC2 的 I2C
                      │  I3C5    ── SMC2 的 I3C
                      ▼
                    SMC2 (NPCM400，目標裝置)
```

- **SMC1**：插在 BMC 的 USB 上。BMC 透過它「借用」SMC1 身上的 GPIO、UART、I2C、I3C……
  這些借用的通道就叫 **OBMF channel**。
- **SMC2**：接在 SMC1 後面。BMC 透過 SMC1 轉送的 I2C / I3C 跟 SMC2 講 MCTP/PLDM，
  也透過 SMC1 轉送的 UART 看 SMC2 的 console。
- SMC2 的 console 可以直接用 `ssh -p 2231 root@<BMC IP>` 看（密碼同 BMC）。

### 三種韌體更新路線

| 指令 | 更新誰 | 走哪條路 | 大約多久一次 |
|---|---|---|---|
| `usb` | SMC1 | MCTP over USB | 約 30 秒 |
| `i3c` | SMC2 | MCTP over OBMF I3C（channel 18） | 約 30 秒 |
| `i2c` | SMC2 | MCTP over OBMF I2C（channel 14） | 約 9 分鐘（I2C 本來就慢） |

---

## 1. 準備工作（只要做一次）

### 1.1 安裝工具

```bash
sudo apt install sshpass curl python3
pip install bitarray          # 做 PLDM 韌體包要用
```

### 1.2 Zephyr 編譯環境

如果你要自己編譯 SMC 韌體，需要先有 west workspace（就是放 `zephyr/` 和
`openbic/` 的那個資料夾），以及 Zephyr SDK 0.16.x。每次開新的終端機都要先執行：

```bash
cd <你的 west workspace>
source .venv/bin/activate        # 你的 python 虛擬環境
source ~/.zephyrrc               # 設定 ZEPHYR_TOOLCHAIN_VARIANT / SDK 路徑
```

> 只想拿別人給的韌體包來測？那 1.2 可以跳過。

### 1.3 確認 BMC 連得到

```bash
ping 192.168.11.2
```

有回應就可以。BMC 預設帳號 `root`，密碼 `0penBmc`（數字 0 開頭）。

---

## 2. 編譯 SMC1 / SMC2 韌體

工具都在這個資料夾：`openbic/meta-nuvoton/smc-npcm400/tools/obmf-test/`

```bash
cd openbic/meta-nuvoton/smc-npcm400/tools/obmf-test
./build-smc-fw.sh all ~/smc-fw      # all = 兩個都編；也可以只寫 smc1 或 smc2
```

跑完後 `~/smc-fw/` 裡會有：

| 檔案 | 是什麼 | 怎麼用 |
|---|---|---|
| `SMC1_SMCNPCM_signed.bin` | SMC1 原始韌體 | 用燒錄器 / `west flash` 燒 |
| `SMC1_pldm.bin` | SMC1 的 PLDM 韌體包 | 給 `obmf-test.sh usb` 用 |
| `SMC2_SMCNPCM_signed.bin` | SMC2 原始韌體 | 用燒錄器 / `west flash` 燒 |
| `SMC2_pldm.bin` | SMC2 的 PLDM 韌體包 | 給 `obmf-test.sh i2c` / `i3c` 用 |

SMC1 和 SMC2 是同一份程式碼，差別只在 SMC2 多加了
`boards/npcm400_evb_smc2.conf` 和 `boards/npcm400_evb_smc2.overlay`。
想手動編譯的話：

```bash
# SMC1
west build -p always -b npcm400_evb -d build_smc1 openbic/meta-nuvoton/smc-npcm400
# SMC2
west build -p always -b npcm400_evb -d build_smc2 openbic/meta-nuvoton/smc-npcm400 -- \
    -DEXTRA_CONF_FILE=boards/npcm400_evb_smc2.conf \
    -DDTC_OVERLAY_FILE=boards/npcm400_evb_smc2.overlay
# 結果在 build_smc1/zephyr/SMCNPCM_signed.bin、build_smc2/zephyr/SMCNPCM_signed.bin
```

### NPCM500 EVB 當 SMC1（只有編譯，還沒上機測過）

如果 SMC1 用的是 **NPCM500 EVB**（不是 NPCM400），改打：

```bash
./build-smc-fw.sh npcm500-smc1 ~/smc-fw
```

會在 `~/smc-fw/` 多出 `NPCM500_SMC1_NPCM5_signed.bin`（原始韌體，`west flash` 燒的就是它）
和 `NPCM500_SMC1_pldm.bin`（PLDM 韌體包）。

> ⚠️ **注意：NPCM500 目前只確認「編得過、包得出來」。**
> 測試環境裡沒有接 NPCM500 EVB，所以：
> - `NPCM500_SMC1_pldm.bin` 還沒有在真的 NPCM500 上用 PLDM 更新過；
> - 這份 SOP 的 `obmf-test.sh`（check / usb / i2c / i3c）都是照
>   「NPCM400 SMC1 + NPCM400 SMC2」的接法寫的，**不能拿來測 NPCM500**。
>
> 等 NPCM500 EVB 接上 BMC 之後，才需要另外驗證。

想手動編譯 NPCM500 的話：

```bash
west build -p always -b npcm500_evb -d build500 openbic/meta-nuvoton/smc-npcm500
# 結果在 build500/zephyr/NPCM5_signed.bin
```

### 2.1 第一次燒錄（板子還沒有能用的韌體時）

板子完全沒韌體、或韌體壞掉時，PLDM 更新不能用，只能用 debugger 燒：

```bash
west flash -d build_smc1      # 燒 SMC1（接 SMC1 的 debugger）
west flash -d build_smc2      # 燒 SMC2（接 SMC2 的 debugger）
```

之後就可以都用第 4 節的 PLDM 更新，不用再接 debugger。

---

## 3. 自己做 PLDM 韌體包

`build-smc-fw.sh` 已經會順便做好，這節是給「手上只有 `SMCNPCM_signed.bin`」的人：

```bash
./make-pldm-pkg.sh SMCNPCM_signed.bin my_pldm.bin            # 版本字串自動用日期時間
./make-pldm-pkg.sh SMCNPCM_signed.bin my_pldm.bin 1.2.3      # 自己指定版本字串
```

- 第一次執行會自動從 GitHub 下載 openbmc 官方的 `pldm_fwup_pkg_creator.py`。
  不能上網的話，自己把它放到這個資料夾，或設定
  `export PLDM_PKG_CREATOR=/path/to/pldm_fwup_pkg_creator.py`。
- 包裝的設定檔是 `../../pldm_fw_package/npcm400.json`，SMC1 和 SMC2 共用同一份
  （裝置識別碼 IANA `0x0000101D`）。**不要改它**，改錯 BMC 就認不得 SMC。
- 怎麼分辨是不是 PLDM 包？用 `xxd -l 16 檔案`，開頭是
  `f018 878c cb7d 4943 9800 a02f 059a ca02` 就是。

> 偷懶小技巧：`obmf-test.sh` 的 `--smc1-fw` / `--smc2-fw` 直接給
> `SMCNPCM_signed.bin` 也行，腳本發現不是 PLDM 包會自己幫你包。

---

## 4. 測試（重點）

全部都用 `obmf-test.sh`，格式是：

```
./obmf-test.sh -b <BMC IP> [--smc1-fw 檔案] [--smc2-fw 檔案] <指令> [次數]
```

BMC 帳密不是 `root` / `0penBmc` 的話，加 `-u 帳號 -p 密碼`。

### 4.1 檢查所有 OBMF channel（每次測試前先跑這個）

```bash
./obmf-test.sh -b 192.168.11.2 check
```

正常的樣子（每行都是 OK，最後是 PASS；ch19 顯示 `WARN` 也算正常）：

```
OK   ch3     IPMI (host KCS)             /dev/ipmi-obmf1-3
OK   ch4+17  memory device + SPI flash   /proc/mtd
OK   ch5-8   GPIO (4 gpiochips)          gpiodetect
OK   ch9     I/O port (POST code)        /dev/obmf1-io-9
OK   ch10-13 I2C controllers (4 buses)   i2cdetect -l
OK   ch14-15 I2C targets (MCTP)          mctpi2c27/28
OK   ch2     serial 0 console            ttyOBMF1_0
OK   ch16    serial 1 = SMC2 console     ttyOBMF1_1 (SSH port 2231)
OK   ch18    I3C bus to SMC2             i3c-0
OK   ch19    I3C bus (nothing attached)  i3c-1
OK   eid-usb SMC1 over USB               EID 8
OK   eid-i2c SMC2 over OBMF I2C          EID 9
OK   eid-i3c SMC2 over OBMF I3C          EID 10
OK   fw-obj  firmware objects (3) named from the board config
SMC2 uptime over the serial console: 1234s
RESULT check PASS
```

每一行在檢查什麼（channel 編號的完整說明見 `../../README.md`）：

| 行 | 意思 | FAIL 時先查 |
|---|---|---|
| ch3 | BMC 有 IPMI KCS 裝置 | SMC1 有沒有開機、USB 有沒有插好 |
| ch4+17 | BMC 看得到 SMC1 的兩顆 flash | 同上 |
| ch5-8 | 4 個 GPIO 控制器 | 同上 |
| ch9 | POST code I/O port | 同上 |
| ch10-13 | 4 條借來的 I2C bus | 同上 |
| ch14-15 | 跟 SMC2 講 MCTP 的 I2C 網卡 | 同上 |
| ch2 / ch16 | 兩個 UART console 服務有跑起來；ch16 就是 SMC2 的 console | SMC2 有沒有開機 |
| ch18 | 接 SMC2 的 I3C bus | SMC1 |
| ch19 | 空的 I3C bus（沒接東西，可能沒有 pull-up，初始化有時會失敗）。失敗時顯示 `WARN`，不算 FAIL，更新測試也不會等它回來 | 不用處理 |
| eid-usb | BMC 透過 USB 找得到 SMC1 | SMC1 |
| eid-i2c / eid-i3c | BMC 透過 I2C / I3C 找得到 SMC2 | SMC2 有沒有開機、線有沒有接好 |
| fw-obj | BMC 上 3 個韌體物件（SMC1-USB、SMC2-I2C、SMC2-I3C）名字都正確，不是 `PLDM_Device_...` 這種預設名 | 在 BMC 上 `systemctl restart pldmd`，等 30 秒再跑；常常出現就回報 |

最後一行「SMC2 uptime」：腳本透過 OBMF serial channel 對 SMC2 console 打
`kernel uptime` 指令，有回數字就代表 serial 轉送是通的。

### 4.2 更新 SMC1（MCTP over USB）

```bash
./obmf-test.sh -b 192.168.11.2 --smc1-fw ~/smc-fw/SMC1_pldm.bin usb        # 1 次
./obmf-test.sh -b 192.168.11.2 --smc1-fw ~/smc-fw/SMC1_pldm.bin usb 200    # 壓力測試 200 次
```

### 4.3 更新 SMC2（MCTP over OBMF I3C）

```bash
./obmf-test.sh -b 192.168.11.2 --smc2-fw ~/smc-fw/SMC2_pldm.bin i3c 20
```

### 4.4 更新 SMC2（MCTP over OBMF I2C）

```bash
./obmf-test.sh -b 192.168.11.2 --smc2-fw ~/smc-fw/SMC2_pldm.bin i2c 20
```

> I2C 很慢，20 次要 3 小時左右。建議用 `nohup` 或 `tmux` 跑，關掉終端機也不會中斷：
> `nohup ./obmf-test.sh -b 192.168.11.2 --smc2-fw ~/smc-fw/SMC2_pldm.bin i2c 20 &`

### 4.5 每一次更新，腳本幫你做了什麼

1. 等 SMC 的 MCTP EID 和 BMC 上的韌體物件（`/xyz/openbmc_project/software/...`）出現
2. 對那個物件呼叫 `StartUpdate`，把韌體包送過去
3. 看 pldmd 的 log，等到 `apply complete`
4. 等 SMC 自己重開機，並確認**所有** channel 和 EID 都回來了（就是 4.1 那份清單）
5. 確認真的是「該重開的那顆」重開了：
   - `usb`：SMC1 在 USB 上重新出現
   - `i2c` / `i3c`：SMC2 的 uptime 歸零，而且 SMC1 沒有被連帶重開
6. 確認韌體物件路徑**跟第一次一樣**（路徑尾巴的數字不能變）

### 4.6 看結果

每一次會印一行：

```
2026-11-03 10:00:00 #3 PASS update=applied took=21s back_in=12s eid=10 reboot=ok smc2_uptime=8s missing=[] object=/xyz/...
```

| 欄位 | 意思 |
|---|---|
| `PASS` / `FAIL` | 這一次成功或失敗 |
| `update=` | `applied` 才是好的；`failed:...`、`timeout`、`pldmd_crashed` 都是壞的 |
| `took=` | 傳韌體花了幾秒 |
| `back_in=` | SMC 重開後，多久所有東西都回來 |
| `reboot=` | `ok` 才是好的（其他值見 4.5 第 5、6 點） |
| `missing=[]` | 中括號裡是空的才好；有東西就是那些 channel/EID 沒回來 |

最後一行是總結：

```
RESULT i3c PASS=20 FAIL=0 / 20
```

**FAIL=0 就是測試通過。** 連續失敗 5 次腳本會自己停下來，不會傻傻一直跑。

所有輸出都會同時存到 `logs/日期-時間-指令.log`，回報問題時把這個檔案附上。

---

## 5. 出問題怎麼辦

| 症狀 | 處理 |
|---|---|
| `Cannot log in to root@...` | IP 錯、BMC 還在開機、或密碼不對（用 `-p`） |
| `Please install sshpass` | `sudo apt install sshpass` |
| `Python module bitarray is missing` | `pip install bitarray` |
| `check` 幾乎全部 FAIL | SMC1 沒開機或 USB 沒插好。重插 USB 或重開 SMC1，等 30 秒再跑 |
| 只有 `eid-i2c` / `eid-i3c` / `ch16` FAIL | SMC2 沒開機或線沒接好；用 `ssh -p 2231 root@<BMC IP>` 看 SMC2 console |
| `has no MCTP endpoint or firmware object` | 同上；也可以在 BMC 上 `systemctl restart mctpd pldmd` |
| `update=failed` 或 `timeout` | 把 `logs/` 的檔案和 BMC 上 `journalctl -u pldmd` 的輸出一起回報 |
| SMC 變磚（PLDM 更新後起不來） | 用第 2.1 節的 `west flash` 救回來 |

### 手動看 SMC 狀態的小抄（在 BMC 上）

```bash
mctp route                                   # 列出所有 MCTP EID
busctl tree xyz.openbmc_project.PLDM         # 列出 BMC 認得的韌體物件
journalctl -u pldmd -f                       # 即時看韌體更新 log
obmc-console-client -i ttyOBMF1_1            # 直接進 SMC2 console（離開按 ~.）
```

---

## 參考

- OCP OBMF-ICP Spec 1.0.0
  - Section 5.5 OBMF Serial Channel
  - Section 5.6 OBMF I2C Controller Channel
  - Section 5.8 OBMF I3C Controller Channel
- DMTF DSP0267 PLDM for Firmware Update
- SMC 韌體與 channel 對應：`../../README.md`
