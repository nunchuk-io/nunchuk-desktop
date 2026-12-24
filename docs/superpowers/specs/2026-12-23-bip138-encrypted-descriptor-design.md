# BIP-138 encrypted descriptor (Desktop) - Design

Ticket: NUN-10539. Nguồn: ảnh design `BIP-138-Encrypted-descriptor-Desktop.png` trong ticket, wiki "BIP-138 wallet backup", `contrib/libnunchuk` tại `47616d1` (chỉ đọc).

## Mục tiêu / Không mục tiêu

Mục tiêu: xuất cấu hình ví ra file `.bip138` đã mã hoá; khôi phục ví từ `.bip138` hoặc `.txt` Base64 bằng key có sẵn trong app.
Không làm: sửa libnunchuk; "Recover group wallet"; import ví ở Recurring payment; xuất dạng `.txt`.
Anti-goal: UI đứng khi đang dò key; ví được tạo mà user không thấy trong danh sách.

## Interface libnunchuk dùng

- `ExportBip138Wallet(wallet_id)` -> chuỗi Base64.
- `RecoverBip138Wallet(backup, name, description, progress(checked, total) -> bool)`: dò lần lượt các key, key khớp thì **lưu ví ngay** rồi trả về `Wallet`. `progress` trả `false` là huỷ.
- Lỗi: `DECRYPT_FAIL` (-1025), `INVALID_FORMAT` (-1020), `ACTION_CANCELED` (-1034), `WALLET_EXISTED`.

## Approaches

A. Nhờ lib thêm API chỉ giải mã, chưa lưu ví. Thoát giữa chừng không để lại ví, nhưng phải chờ team lib.
B. (Anh đã chọn) Dùng API hiện tại với tên tạm, user đặt tên xong thì đổi tên. Làm được ngay; thoát giữa chừng thì ví còn lại với tên tạm.
C. App tự dò key bằng `Utils::ParseLiana`. Không lưu ví, nhưng hàm này viết cho file Liana và bỏ bước verify descriptor. Bỏ.

## Các phần

### 1. Export

Wallet config -> Export -> Export wallet configuration -> "As encrypted descriptor (BIP-138)", nằm ngay dưới "As descriptor", hiện với mọi loại ví.

1. Popup "Encrypted descriptor", nút Cancel / Export. Nội dung: "Your wallet configuration, encrypted (BIP-138). Safe to store online, such as in cloud storage or email." và "Any key in this wallet can open it. A key's xpub alone is enough, so keep your xpubs private."
2. Export -> hộp thoại lưu, tên mặc định `<tên ví>.bip138`.
3. App giải Base64 và ghi bytes gốc. Ghi được thì tắt nhắc backup như BSMS; lỗi thì hiện toast và giữ nguyên nhắc backup.

### 2. Đọc và nhận dạng file

Một hàm đọc file dạng binary, chỉ để nhận dạng BIP-138 theo nội dung, không theo đuôi file. Kết quả luôn là chuỗi Base64 sạch; app không đưa bytes gốc qua `QString` vì sẽ hỏng dữ liệu.

- Bắt đầu bằng `BIP138` -> mã hoá Base64.
- Không phải -> bỏ BOM, khoảng trắng, xuống dòng, giải Base64; kết quả bắt đầu bằng `BIP138` -> mã hoá lại Base64.
- Còn lại, hoặc file lớn hơn 5 MB -> không phải BIP-138.

Không phải BIP-138 thì chạy nguyên đường đọc cũ (`ImportDataViaFile` + `ParseWalletDescriptor`), không đổi cách đọc BSMS.

| Menu | File BIP-138 | File khác |
|---|---|---|
| Recover via encrypted descriptor (BIP-138) (mới, dưới "Recover via BSMS/descriptors") | Recover (phần 3) | Toast báo file không hợp lệ |
| Recover via BSMS/descriptors | Recover (phần 3) | Như hiện tại |
| Recover via COLDCARD | Như hiện tại, không nhận BIP-138 | Như hiện tại |

### 3. Recover

1. Chạy `RecoverBip138Wallet` ở thread nền. Tên tạm là tên file bỏ đuôi; rỗng thì dùng "Recovered wallet". Cờ huỷ là `std::atomic<bool>`; tiến trình và kết quả trả về main thread bằng queued call. Đang chạy thì không nhận lần chạy thứ hai.
2. Popup "Opening your backup...", thanh tiến trình, "Trying key X of N" (X = `min(checked + 1, total)`), nút Cancel. Popup chặn thao tác phía sau, không đóng bằng Esc hay bấm ra ngoài. N = 0 thì không hiện popup này.
3. Kết quả:

| Kết quả | App làm |
|---|---|
| Thành công | Nhớ id ví vừa tạo, tải lại danh sách, sang màn đặt tên có sẵn |
| `DECRYPT_FAIL` | Popup "Can't open this backup" (phần 4) |
| `ACTION_CANCELED` | Đóng popup, tải lại danh sách ví, ở lại Create wallet |
| `WALLET_EXISTED` (-2008) | Đóng popup, toast "This wallet already exists in the app." |
| Lỗi khác | Đóng popup, toast lỗi từ lib |

4. Màn đặt tên điền sẵn tên tạm. Continue: có id ví vừa recover và trùng với ví đang đặt tên thì lấy ví mới nhất bằng `GetWallet(id)` rồi đổi tên; không thì tạo ví như flow BSMS hiện tại. Xong thì chọn ví và hiện toast thành công như hiện tại.
5. Để trống tên thì giữ tên tạm. Đổi tên lỗi thì hiện toast và ở lại màn đặt tên.
6. Đóng màn đặt tên: ví giữ tên tạm, app xoá id đã nhớ trong `EVT_ONS_CLOSE_ALL_REQUEST_HANDLER`, và xoá lại ở đầu mỗi lần recover, để lần recover BSMS sau không đổi tên nhầm.
7. Backup của ví đã archive recover ra ví thường, vì lib `47616d1` không lưu cờ archive khi tạo ví.
8. Đăng xuất: huỷ dò key, xoá backup và callback trước khi đóng instance. Thoát app: dừng dò ở key kế tiếp.

Đổi tên dùng `bridge::UpdateWallet(wallet, msg)`. Không dùng `bridge::nunchukUpdateWallet`: hàm đó ghi đè ví đang mở ở Home và không trả lỗi ra ngoài.

### 4. Không key nào mở được

Popup "Can't open this backup": "None of your keys can open it. Add one of this wallet's keys, then try again." Nút Cancel / Add key.

- Add key: giữ nội dung backup trong RAM, mở flow Add key có sẵn. Thêm hàm trong `QSignerManagement` theo mẫu `requestCreateSignerFromClaimScreen`, đăng ký đủ 4 callback: master, remote (airgap), software, xprv.
- Thêm key xong: quay lại Create wallet và tự chạy lại phần 3. Vẫn không khớp thì hiện lại popup này.
- Cancel, hoặc đóng flow Add key mà không thêm key: xoá backup trong RAM và callback trong `EVT_ONS_CLOSE_ALL_REQUEST_HANDLER` và `EVT_ONS_CLOSE_REQUEST_HANDLER`. Nút quay lại ở màn đặt tên software key gửi sự kiện thứ hai và đưa thẳng về Home, nên tính là đã rời flow.
- Callback chỉ chạy lại recover khi còn backup đang chờ. Mỗi lần thử lại xoá hết callback còn lại, để lần thêm key sau không tự chạy recover.

## Chỗ đụng tới

- `ifaces/nunchuckiface`, `ifaces/bridgeifaces`: hai hàm bọc export và recover.
- `ifaces/Bip138File` (mới): đọc/ghi binary, nhận dạng BIP-138.
- `Models/Wallets/WalletIO`: export. `Models/Wallets/Bip138Recovery` (mới): trạng thái recover, tiến trình, huỷ, backup đang chờ, id ví vừa recover. `Models/OnBoardingModel`: chỉ xoá trạng thái cũ khi import QR.
- `Models/Signers/QSignerManagement`, `Views/STATE_ID_SCR_ONBOARDING.cpp`, `Views/STATE_ID_ROOT.cpp`.
- `QWalletConfig.qml`, `QAddAWallet.qml`, một popup tiến trình mới.
- `localization/STR_QML.js` cho chuỗi mới. Submodule đã ở `47616d1`. Không comment trong code.

## Giới hạn đã biết

- Cancel chỉ có tác dụng giữa hai key. Key hardware chưa có xpub lưu sẵn thì lib hỏi thiết bị, nên có thể chậm; thiết bị không cắm thì key đó bị bỏ qua, nên có thể ra "Can't open this backup" dù key đó đúng.
- Ví escrow: lib chưa export được BIP-138, nên app ẩn mục này.
- Đăng xuất hoặc thoát app đúng lúc lib đang chờ thiết bị phần cứng vẫn có thể crash. Đây là rủi ro chung của app, cần sửa riêng ở cách giữ instance.
- N là số thư mục signer trong lib, có thể lớn hơn số key user thấy.
- Bấm Cancel đúng lúc key vừa khớp thì ví vẫn được tạo với tên tạm và hiện trong danh sách.

## Quyết định của tôi (cần soát)

- Tên tạm lấy theo tên file, không có thì "Recovered wallet".
- Thoát ở màn đặt tên thì giữ ví, không xoá.
- Export BIP-138 cũng tắt nhắc backup.
- `.bip138` ghi bytes gốc, không ghi Base64.
- Group wallet và Recurring payment để ngoài ticket này.

## Cần hỏi người viết ticket hoặc designer (không chặn việc code)

- "BSMS/descriptor import" có gồm Recurring payment không? Nếu có thì cần lib thêm API chỉ giải mã.
- Popup "Can't open this backup" có thêm câu nhắc cắm và mở khoá thiết bị không?
- Câu "Safe to store online" có cần nói rõ ai có xpub của ví thì xem được số dư không?

## Kiểm thử

- Export rồi recover lại: single-sig, multisig, miniscript, taproot; id ví phải trùng.
- Recover từ `.bip138`, `.txt` Base64, `.txt` có xuống dòng; từ cả hai menu.
- Không có key nào; có key nhưng sai; thêm key software, xprv, airgap, hardware rồi tự thử lại.
- Rời Add key giữa chừng, sau đó thêm key từ Home: không được tự chạy recover.
- Cancel khi đang dò; đóng màn đặt tên; để trống tên; ví đã tồn tại; file hỏng; ghi file vào chỗ không có quyền.
- Đang mở ví A ở Home, recover ví B: ví A không bị đổi tên hay dữ liệu.
- Recover BIP-138, đóng màn đặt tên, recover BSMS: tên vào đúng ví.
- Đóng Add key bằng X rồi tạo hot key: không được tự chạy recover. Bấm quay lại ở màn đặt tên software key: về Home, thêm key sau đó không tự chạy recover.
- `.txt` có BOM; descriptor nhiều dòng CRLF; file BIP-138 ở menu COLDCARD; file `.bip138` do Liana tạo; backup khác network.
- Hardware không cắm; airgap có xpub khác path; backup của ví archive; cancel đúng lúc key khớp rồi recover lại.
- Ví escrow không có mục export BIP-138. Đăng xuất và thoát app khi đang dò; đăng xuất khi đang chờ thêm key.
- Export ví legacy, assisted, group; ghi đè file đã có; ví vừa recover hiện số dư và lịch sử sau khi scan.
- Hồi quy: recover BSMS, descriptor, COLDCARD, export BSMS vẫn như cũ.

## Việc để người dựng quyết

Layout pixel, tên file QML, tên hàm và signal, icon menu (mặc định dùng icon recover có sẵn).
