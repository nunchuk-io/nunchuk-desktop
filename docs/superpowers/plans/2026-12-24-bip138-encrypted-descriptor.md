# BIP-138 Encrypted Descriptor (Desktop) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Xuất cấu hình ví ra file `.bip138` đã mã hoá và khôi phục ví từ file đó bằng key có sẵn trong app.

**Architecture:** `Bip138File` nhận dạng và đọc/ghi file, luôn trả Base64 sạch. `nunchukiface`/`bridge` bọc hai API của lib. `Bip138Recovery` (singleton QML) giữ toàn bộ trạng thái recover: chạy nền, tiến trình, huỷ, backup đang chờ key, ví vừa recover. QML chỉ đọc trạng thái và gọi slot.

**Tech Stack:** Qt 6.11 / QML, C++23, libnunchuk `47616d1` (chỉ đọc), CMake + Ninja.

**Spec:** `docs/superpowers/specs/2026-12-23-bip138-encrypted-descriptor-design.md`

## Global Constraints

- Không sửa `contrib/*`. Không comment giải thích trong source.
- Chuỗi QML mới vào `localization/STR_QML.js`, từ `STR_QML_2662`. Chuỗi C++ mới vào `localization/STR_CPP.h`, từ `STR_CPP_142`. Không chạy `generate_app_strings.py`: các chuỗi này không dùng qua `AppStrings`.
- Không đưa bytes gốc của backup qua `QString`; giữa các lớp chỉ truyền Base64.
- Không ghi nội dung backup vào log.
- Đổi tên ví bằng `bridge::UpdateWallet(wallet, msg)`, không dùng `bridge::nunchukUpdateWallet`.
- Build: `ninja -C /Users/barontong/Desktop/nunchuk/branches/github/build/Qt_6_11_0_for_macOS-Debug`
- Repo chưa có test framework, không thêm mới. `Bip138File` có test chạy riêng ngoài repo; phần còn lại kiểm bằng build và checklist trên testnet.
- Chỉ commit khi anh Baron cho phép. Author và committer là Baron Tong; message không có dòng nào nhắc Claude/Anthropic.

## Review Focus

- App đóng hết popup lúc đang dò key (sự kiện nền gửi `EVT_ONS_CLOSE_ALL_REQUEST`): việc dò dừng, không tự bật màn đặt tên; ví lỡ tạo xong vẫn hiện trong danh sách (Task 3).
- Sign-out hoặc đổi mode lúc đang dò: việc dò bị huỷ, kết quả của phiên cũ bị bỏ qua (Task 3).
- Bấm quay lại ở màn đặt tên software key: app về Home, tính là rời flow; thêm key sau đó không tự recover (Task 4).
- Thêm key xong vẫn không mở được, thêm tiếp key thứ hai: vẫn tự thử lại (Task 4).
- Ghi đè file cũ mà ghi lỗi: file cũ còn nguyên, nhắc backup vẫn bật (Task 1, Task 2).

## File Structure

| File | Trách nhiệm |
|---|---|
| `ifaces/Bip138File.{h,cpp}` (mới) | Nhận dạng, đọc, ghi file. Chỉ phụ thuộc QtCore |
| `ifaces/nunchuckiface.{h,cpp}`, `ifaces/bridgeifaces.{h,cpp}` | Bọc API của lib |
| `Models/Wallets/WalletIO.{h,cpp}` | Export |
| `Models/Wallets/Bip138Recovery.{h,cpp}` (mới) | Trạng thái và luồng recover |
| `Models/Signers/QSignerManagement.{h,cpp}` | Mở Add key và gọi lại recover |
| `Views/STATE_ID_SCR_ONBOARDING.cpp`, `Views/STATE_ID_ROOT.cpp`, `Models/OnBoardingModel.cpp`, `app/main.cpp` | Nối sự kiện, xoá trạng thái, đăng ký QML |
| `Qml/Components/customizes/Popups/QPopupBip138Recovery.qml` (mới) | Popup tiến trình |
| `QWalletConfig.qml`, `QAddAWallet.qml`, `QRecoverWalletNameEdit.qml` | Menu, popup, điền sẵn tên |

---

### Task 1: Đọc/ghi file và lớp bọc lib

**Files:**
- Create: `ifaces/Bip138File.h`, `ifaces/Bip138File.cpp`
- Modify: `ifaces/nunchuckiface.{h,cpp}` (cạnh `ExportWallet`), `ifaces/bridgeifaces.{h,cpp}` (cạnh `UpdateWallet`)
- Test: `<scratch>/bip138test/main.cpp`, ngoài repo

**Interfaces:**
- Produces:
  - `QString Bip138File::parse(const QByteArray &data)`: Base64 sạch, hoặc rỗng nếu không phải BIP-138
  - `QString Bip138File::read(const QString &localPath)`: như trên, đọc từ file
  - `bool Bip138File::write(const QString &localPath, const QString &base64)`: ghi bytes gốc
  - `QString bridge::ExportBip138Wallet(const QString &wallet_id, QWarningMessage &msg)`
  - `nunchuk::Wallet bridge::RecoverBip138Wallet(const QString &backup, const QString &name, std::function<bool(int, int)> progress, QWarningMessage &msg)`

- [ ] **Step 1: Build nền.** Chạy lệnh build khi chưa sửa gì. Expected: build xong với lib `47616d1`. Lỗi thì dừng và báo, không sửa `contrib`.
- [ ] **Step 2: Viết test**

```cpp
#include "Bip138File.h"
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %d: %s\n", __LINE__, #x); ++failed; } } while (0)
int main() {
    int failed = 0;
    const QByteArray raw = QByteArray("BIP138") + QByteArray::fromHex("0001ff80c3280a0d00fe");
    const QByteArray b64 = raw.toBase64();
    const QString want = QString::fromLatin1(b64);
    CHECK(Bip138File::parse(raw) == want);
    CHECK(Bip138File::parse(b64) == want);
    CHECK(Bip138File::parse(b64.left(8) + "\r\n" + b64.mid(8) + "\n\n") == want);
    CHECK(Bip138File::parse("\xEF\xBB\xBF" + b64) == want);
    CHECK(Bip138File::parse("").isEmpty());
    CHECK(Bip138File::parse("BSMS 1.0\nwsh(sortedmulti(2,xpub))\n").isEmpty());
    CHECK(Bip138File::parse(QByteArray("hello").toBase64()).isEmpty());
    CHECK(Bip138File::parse(b64 + "!").isEmpty());
    CHECK(Bip138File::parse(raw + QByteArray(5 * 1024 * 1024, 'a')).isEmpty());
    QTemporaryDir dir;
    const QString path = dir.filePath("w.bip138");
    CHECK(Bip138File::write(path, want));
    QFile f(path);
    CHECK(f.open(QIODevice::ReadOnly) && f.readAll() == raw);
    CHECK(Bip138File::read(path) == want);
    CHECK(!Bip138File::write(path, "not base64"));
    CHECK(Bip138File::read(path) == want);
    CHECK(!Bip138File::write(dir.filePath("missing/w.bip138"), want));
    CHECK(Bip138File::read(dir.filePath("missing.bip138")).isEmpty());
    std::printf(failed ? "%d FAILED\n" : "ALL PASS\n", failed);
    return failed;
}
```

- [ ] **Step 3: Chạy test, phải lỗi** vì chưa có `Bip138File.h`. Chạy từ thư mục test:

```bash
R=/Users/barontong/Desktop/nunchuk/branches/github/nunchuk-desktop; Q=/Users/barontong/Qt/6.11.0/macos/lib; clang++ -std=c++20 -I$R/ifaces -F$Q -I$Q/QtCore.framework/Headers main.cpp $R/ifaces/Bip138File.cpp -framework QtCore -Wl,-rpath,$Q -o t && ./t
```

- [ ] **Step 4: Viết `Bip138File`.** Giới hạn 5 MB, kiểm trước khi đọc. Giải Base64 chế độ strict (`AbortOnBase64DecodingErrors`). Ghi bằng `QSaveFile`. `write` trả `false` nếu chuỗi không giải ra magic `BIP138`.
- [ ] **Step 5: Chạy lại lệnh Step 3.** Expected: `ALL PASS`.
- [ ] **Step 6: Thêm hàm bọc** theo khuôn try/catch của `nunchukiface::ExportWallet`:
  - `std::string nunchukiface::ExportBip138Wallet(const std::string &wallet_id, QWarningMessage &msg)`
  - `nunchuk::Wallet nunchukiface::RecoverBip138Wallet(const std::string &backup, const std::string &name, std::function<bool(int, int)> progress, QWarningMessage &msg)`, truyền `description` rỗng, lỗi thì trả `nunchuk::Wallet(false)`
  - Hai hàm `bridge` ở trên gọi thẳng vào đây
- [ ] **Step 7: Build.** Expected: không lỗi.
- [ ] **Step 8: Commit** (khi được phép): `Add BIP-138 file helper and lib wrappers`

---

### Task 2: Export

**Files:**
- Modify: `Models/Wallets/WalletIO.{h,cpp}`, `Qml/Components/customizes/Wallets/QWalletConfig.qml` (`exportConfigurationMenu`, ngay sau mục `STR_QML_1869`), `localization/STR_QML.js`, `localization/STR_CPP.h`

**Interfaces:**
- Consumes: `bridge::ExportBip138Wallet`, `Bip138File::write`
- Produces: slot `bool WalletIO::requestExportWalletViaBIP138(const QString &file)`

- [ ] **Step 1: Thêm chuỗi**

```js
var STR_QML_2662 = qsTr("As encrypted descriptor (BIP-138)")
var STR_QML_2663 = qsTr("Encrypted descriptor")
var STR_QML_2664 = qsTr("Your wallet configuration, encrypted (BIP-138). Safe to store online, such as in cloud storage or email.")
var STR_QML_2665 = qsTr("Any key in this wallet can open it. A key's xpub alone is enough, so keep your xpubs private.")
```

`STR_CPP_142` = `"Unable to write the encrypted descriptor file."`

- [ ] **Step 2: Viết `requestExportWalletViaBIP138`.** Đường dẫn qua `qUtils::QGetFilePath`. Lib lỗi: toast `msg`. Ghi lỗi: toast `STR_CPP_142`. Chỉ khi ghi xong mới `setNeedBackup(false)` như `requestExportWalletViaBSMS`.
- [ ] **Step 3: Thêm mục menu `STR_QML_2662`**, `visible: !walletInfo.walletEscrow`. Bấm thì đóng menu và mở `QPopupInfoTwoButtons`: `title` 2663, `contentText` 2664, `contentTextTwo` 2665, `isVertical: false`, nút `STR_QML_035` (Cancel) và `STR_QML_323` (Export). Export mở `exportDialog` với tên `RoomWalletData.getValidFilename(walletInfo.walletName) + ".bip138"`.
- [ ] **Step 4: Build rồi kiểm tay**
  - [ ] File xuất ra có 6 byte đầu là `BIP138` (`head -c 6 <file>`).
  - [ ] Ví đang nhắc backup: export xong hết nhắc.
  - [ ] Lưu vào thư mục không có quyền ghi: có toast, vẫn còn nhắc backup.
  - [ ] Ghi đè file đã có: thành công.
  - [ ] Bấm Cancel ở popup và ở hộp thoại lưu: không tạo file.
  - [ ] Ví single-sig, multisig, miniscript, taproot, legacy, group, assisted: ra file hoặc toast lỗi rõ ràng. Ví escrow: không có mục này.
- [ ] **Step 5: Commit** (khi được phép): `Export wallet as encrypted descriptor (BIP-138)`

---

### Task 3: Recover và đặt tên

**Files:**
- Create: `Models/Wallets/Bip138Recovery.{h,cpp}`, `Qml/Components/customizes/Popups/QPopupBip138Recovery.qml` (thêm vào `qml.qrc`)
- Modify: `app/main.cpp:412` (context property `Bip138Recovery`), `Views/STATE_ID_SCR_ONBOARDING.cpp`, `Views/STATE_ID_ROOT.cpp` (`EVT_ONS_CLOSE_ALL_REQUEST_HANDLER`), `Models/OnBoardingModel.cpp` (`importQrHotWallet`), `QAddAWallet.qml`, `QRecoverWalletNameEdit.qml`, hai file chuỗi

**Interfaces:**
- Consumes: `Bip138File::read`, `bridge::RecoverBip138Wallet`, `bridge::nunchukGetOriginWallet`, `bridge::UpdateWallet`, `bridge::nunchukInstanceToken`, `runInThread`
- Produces, trong `class Bip138Recovery final : public QObject`:
  - `static Bip138Recovery *instance()`
  - `Q_PROPERTY(QString state ...)`: `""`, `"running"`, `"canceling"`, `"needKey"` (dùng ở Task 4)
  - `Q_PROPERTY(int checked ...)`, `Q_PROPERTY(int total ...)`, `Q_PROPERTY(QString recoveredName ...)`
  - `void start(const QString &backup, const QString &tempName)`
  - `bool hasRecoveredWallet() const`, `bool renameRecovered(const QString &name, QString &walletId, QString &finalName)`
  - `void reset()`, slot `void cancel()`

- [ ] **Step 1: Thêm chuỗi**

```js
var STR_QML_2666 = qsTr("Recover via encrypted descriptor (BIP-138)")
var STR_QML_2667 = qsTr("Opening your backup...")
var STR_QML_2668 = qsTr("Trying key %1 of %2")
```

`STR_CPP_143` = `"This file isn't a BIP-138 encrypted descriptor."`, `STR_CPP_144` = `"This wallet already exists in the app."`, `STR_CPP_145` = `"Another backup is still being opened. Please try again in a moment."`

- [ ] **Step 2: Viết `start`.**
  - Còn việc cũ chưa dừng hẳn: toast `STR_CPP_145` rồi thôi. Cờ bận chỉ hạ khi lib đã trả về, không hạ trong `reset()`.
  - Mỗi lần chạy có một số hiệu tăng dần và một `std::shared_ptr<std::atomic<bool>>` để huỷ. Lưu thêm `nunchukInstanceToken()` lúc bắt đầu.
  - Hàm `progress` chạy ở thread nền: đẩy `checked`, `total` về main thread bằng queued call, chỉ nhận nếu đúng số hiệu; trả `false` khi có cờ huỷ, khi instance đã đổi hoặc khi `appShuttingDown()`.
- [ ] **Step 3: Xử lý kết quả ở main thread**

| Tình huống | Xử lý |
|---|---|
| `nunchukInstanceToken()` đã đổi | Bỏ qua |
| Đã `reset()` giữa chừng, ví đã tạo | `startReloadWallets()`, toast "`<tên>` has been successfully recovered", không mở màn đặt tên |
| Đã `reset()` giữa chừng, lỗi bất kỳ | `startReloadWallets()`, không toast |
| Thành công | Nhớ id và tên, `setNewWalletInfo(QWalletPtr(new Wallet(wallet)))`, `startReloadWallets()`, `OnBoardingModel::setScreenFlow("updateWalletName")` |
| `NunchukException::ACTION_CANCELED` (-1034) | `startReloadWallets()`, `state = ""` |
| `StorageException::WALLET_EXISTED` (-2008) | Toast `STR_CPP_144`, `state = ""` |
| Lỗi khác, gồm `DECRYPT_FAIL` tới khi xong Task 4 | Toast lỗi của lib, `state = ""` |

- [ ] **Step 4: Viết `cancel`, `reset`, `renameRecovered`**
  - `cancel`: bật cờ huỷ, `state = "canceling"`.
  - `reset`: bật cờ huỷ nếu đang chạy, tăng số hiệu, xoá id, tên và `state`.
  - `hasRecoveredWallet`: có id và id trùng `newWalletInfoPtr()->walletId()`.
  - `renameRecovered`: tên trim xong mà rỗng thì giữ tên tạm và không gọi `UpdateWallet`. Còn lại lấy ví bằng `nunchukGetOriginWallet`, `set_name`, `UpdateWallet`. Lỗi thì toast và trả `false`.
- [ ] **Step 5: Nối vào `STATE_ID_SCR_ONBOARDING.cpp`**
  - Đầu nhánh `recover-existing-wallet`: gọi `reset()`.
  - `recoverType` mới `recover-via-bip138`: `Bip138File::read`; rỗng thì toast `STR_CPP_143`, có thì `start`.
  - `recover-via-bsms-config-file`: `Bip138File::read` trước; có thì `start`, rỗng thì chạy `ImportWalletDescriptor` như cũ.
  - `recover-via-coldcard`: giữ nguyên, không dò BIP-138.
  - Tên tạm: `QFileInfo(file_path).completeBaseName().trimmed()`, rỗng thì `"Recovered wallet"`.
  - Đầu nhánh `update-new-wallet-name`: nếu `hasRecoveredWallet()` thì `renameRecovered`. Thành công thì chép id ra biến cục bộ, gửi `EVT_ONS_CLOSE_ALL_REQUEST`, rồi `selectWalletWhenReady`, `startReloadWallets`, toast như nhánh cũ. Thất bại thì ở lại màn. Cả hai đều `return`, không rơi xuống `nunchukCreateWallet`.
- [ ] **Step 6:** Gọi `Bip138Recovery::instance()->reset()` trong `EVT_ONS_CLOSE_ALL_REQUEST_HANDLER`, `EVT_ONS_CLOSE_REQUEST_HANDLER`, ở đầu `importQrHotWallet` và ở đầu phần chạy trễ trong `ClientController::requestSignout`, trước `Draco::signout()`.
- [ ] **Step 7: QML**
  - `QPopupBip138Recovery` dựa trên `QPopup`, `closePolicy: Popup.NoAutoClose`: tiêu đề 2667, thanh tiến trình `checked / total`, dòng `STR_QML_2668` với `Math.min(checked + 1, total)` và `total`, nút Cancel gọi `Bip138Recovery.cancel()`, bị khoá khi `canceling`.
  - `QAddAWallet`: mục `STR_QML_2666` ngay dưới `STR_QML_037`, mở `fileDialog` với `recoverType = "recover-via-bip138"`. Tăng `menuWidth` nếu chữ bị cắt.
  - `QAddAWallet`: popup mở khi `state` là `running` hoặc `canceling` và `total > 0`, đóng khi hết. Đồng bộ cả trong `Component.onCompleted`, vì sau khi thêm key màn này được tạo lại.
  - `QRecoverWalletNameEdit`: `Component.onCompleted` điền `Bip138Recovery.recoveredName` vào `_walletName.textInputted`. Flow BSMS nhận chuỗi rỗng như hiện tại.
- [ ] **Step 8: Build rồi kiểm tay**
  - [ ] Export, xoá ví, recover từ `.bip138`: id ví, địa chỉ đầu, số dư và lịch sử giống ban đầu. Làm với single-sig, multisig, miniscript, taproot.
  - [ ] Recover từ `.txt` Base64 (`base64 -i w.bip138 -o w.txt`), bản có xuống dòng và bản có BOM, ở cả hai menu.
  - [ ] Đổi tên, để trống tên, đóng màn đặt tên: tên ví đúng như design, ví có trong danh sách.
  - [ ] Đang mở ví A, recover ví B: ví A giữ nguyên tên và dữ liệu.
  - [ ] Recover BIP-138, đóng màn đặt tên, recover BSMS: tên vào đúng ví BSMS.
  - [ ] Recover ví đã có: toast `STR_CPP_144`.
  - [ ] Cancel khi đang dò: dừng, ở lại Create wallet. Recover lại được ngay sau đó.
  - [ ] Backup của ví archive: ví hiện trong danh sách chính.
  - [ ] File bất kỳ ở menu mới: toast `STR_CPP_143`. File BIP-138 ở menu COLDCARD: báo lỗi như hiện tại.
  - [ ] Backup testnet mở ở mainnet; file `.bip138` do Liana tạo: ghi lại kết quả, không crash.
  - [ ] Tạm chèn `EVT_ONS_CLOSE_ALL_REQUEST` sau 1 giây khi đang dò: không bật màn đặt tên. Làm lại với sign-out. Gỡ đoạn chèn, kiểm bằng `git diff`.
  - [ ] Hồi quy: BSMS, descriptor một dòng và nhiều dòng CRLF, COLDCARD, QR, file DB vẫn như cũ.
- [ ] **Step 9: Commit** (khi được phép): `Recover wallet from encrypted descriptor (BIP-138)`

---

### Task 4: Không key nào mở được, thêm key rồi thử lại

**Files:**
- Modify: `Models/Wallets/Bip138Recovery.{h,cpp}`, `Models/Signers/QSignerManagement.{h,cpp}`, `QAddAWallet.qml`, `localization/STR_QML.js`

**Interfaces:**
- Consumes: Task 3 `Bip138Recovery`, `clearExecute()`, bốn hàm `registerCreate*`
- Produces:
  - `Bip138Recovery`: slot `void addKey()`, slot `void dismiss()`, `void retry()`, `bool isWaitingForKey() const`
  - `void QSignerManagement::requestCreateSignerFromBip138Recovery()`

- [ ] **Step 1: Thêm chuỗi**

```js
var STR_QML_2669 = qsTr("Can't open this backup")
var STR_QML_2670 = qsTr("None of your keys can open it. Add one of this wallet's keys, then try again.")
```

- [ ] **Step 2: Đổi xử lý `DECRYPT_FAIL`:** giữ backup và tên tạm trong RAM, `state = "needKey"`. Mọi kết quả khác xoá backup.
- [ ] **Step 3: Viết các hàm**
  - `dismiss`: xoá backup, `state = ""`.
  - `addKey`: nhớ `screenFlow` hiện tại (`addAWallet` hoặc `claimAddAWallet`), bật cờ chờ key, `state = ""`, gọi `requestCreateSignerFromBip138Recovery()`.
  - `retry`: không còn chờ key thì không làm gì. Còn thì tắt cờ, `clearExecute()`, rồi `start` với backup và tên đã giữ.
  - `reset` của Task 3: xoá thêm backup; nếu đang chờ key thì gọi `clearExecute()`. Không chờ key thì không đụng callback, vì flow khác cũng dùng chúng.
- [ ] **Step 4: Viết `requestCreateSignerFromBip138Recovery`** theo khuôn `requestCreateSignerFromClaimScreen`, đăng ký đủ bốn callback master, remote, software, xprv. Callback:
  - `isWaitingForKey()` là `false`: trả `false`.
  - Còn lại: `setCurrentFlow(FLOW_NONE)`, đặt lại `screenFlow` đã nhớ, gửi `EVT_ONBOARDING_REQUEST`, gọi `retry()` qua `timeoutHandler(0, ...)`, trả `true`.
- [ ] **Step 5: Popup trong `QAddAWallet`:** `QPopupInfoTwoButtons`, `closePolicy: Popup.NoAutoClose`, `title` 2669, `contentText` 2670, nút `STR_QML_035` gọi `dismiss()` và `STR_QML_083` (Add key) gọi `addKey()`. Mở khi `state === "needKey"`, đồng bộ cả trong `Component.onCompleted`.
- [ ] **Step 6: Build rồi kiểm tay**
  - [ ] Không có key nào: hiện thẳng popup này, không thấy popup tiến trình.
  - [ ] Thêm đúng key bằng từng cách: seed mới nhập lại, hot key, XPRV, airgap, hardware. Tất cả tự thử lại và sang màn đặt tên (hot key là key mới nên phải hiện lại popup).
  - [ ] Thêm key sai rồi thêm tiếp key đúng: lần hai vẫn tự thử lại.
  - [ ] Bấm quay lại ở màn đặt tên software key, rồi thêm key từ Home: không tự recover.
  - [ ] Đóng Add key bằng X, sau đó tạo hot key và thêm key airgap từ Home: không tự recover.
  - [ ] Đóng Add key bằng X, sau đó thêm key trong flow tạo ví miniscript và group: flow đó chạy như cũ.
  - [ ] Cancel ở popup rồi thêm key từ Home: không tự recover.
  - [ ] Hardware không cắm: ra popup này. Cắm vào, chọn lại file: mở được.
  - [ ] Airgap có xpub khác path với ví: ra popup này; thêm key đúng path thì mở được.
- [ ] **Step 7: Soát lần cuối.** `git diff --stat` không có `contrib`; diff không có comment mới, log nội dung backup hay đoạn chèn tạm. Chạy lại test Task 1.
- [ ] **Step 8: Commit** (khi được phép): `Offer Add key when no key opens the BIP-138 backup`

---

## Chưa kiểm chứng

- Chưa build app với lib `47616d1`; Task 1 Step 1 kiểm việc này trước.
- Sign-out giữa lúc lib đang chạy là rủi ro chung của app, vì instance bị huỷ ngay. Plan này huỷ việc dò trước khi sign-out, nhưng không chờ lần gọi lib đang chạy.
- Ba câu hỏi cho người viết ticket/designer trong design không chặn plan. Nếu đổi câu chữ thì chỉ sửa chuỗi.
