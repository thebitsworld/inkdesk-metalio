# Kế hoạch: mic và loa, trợ lý AI, ứng dụng từ thẻ nhớ, giả lập game

Lập ngày 29/11/2026 cho inkdesk-metalio (firmware riêng, ESP-IDF 6.1, ESP32-S31).
Chưa làm gì trong số này; số tuần là ước lượng.

## Tóm tắt và thứ tự đề xuất

| # | Chức năng | Phụ thuộc | Ước lượng | Rủi ro |
| --- | --- | --- | --- | --- |
| 1 | Mic và loa | — | 1-2 tuần | Trung bình (chip Bluetooth, tài liệu thiếu) |
| 2 | Trợ lý AI: xiaozhi mặc định, thêm key Gemini / ChatGPT / Claude | 1 (giọng nói); phần chữ làm được trước | 3-5 tuần | Trung bình (RAM khi Wi-Fi + TLS + âm thanh) |
| 3 | Chạy ứng dụng từ thẻ nhớ (Lua, rồi ELF của hãng) | — (ELF ghi âm/phát cần 1) | 4-6 tuần | Thấp (Lua), trung bình (ELF không sandbox) |
| 4 | Giả lập game (Game Boy trước) | 3 (danh sách app, phím), 1 (tiếng) | 3-6 tuần | Cao ở phần màn nhanh (lưu ảnh trên màn) |

Thứ tự đề xuất: **3 và 1 song song** (không đụng nhau) → **2** → **4**.
Giả lập để cuối vì phần màn nhanh cần nghiên cứu và có rủi ro cho tấm màn.

Ngân sách hiện tại (bản fe801dd): app 3,9 MB trên phân vùng 7,3 MB (còn 46%),
PSRAM trống ~14 MB, RAM trong trống ~207 KB. RAM trong là chỗ chật nhất:
Wi-Fi + TLS + âm thanh cùng lúc phải đo; giả lập và Wi-Fi không chạy cùng lúc.

Thay đổi quyết định: ROADMAP "Open decisions" mục 3 (28/11: "chỉ Gemini, không
backend, không xiaozhi") được thay bằng chức năng 2 dưới đây — cần sửa ROADMAP
khi kế hoạch này được duyệt.

---

## 1. Mic và loa

**Phần cứng** (docs/vendor/ble_chip-audio-protocol.md, firmware hãng
`metalio_audio.cc`, `bt_audio_codec.cc`): mic và loa không nối thẳng vào ESP mà
qua chip âm thanh Bluetooth.
- Điều khiển: UART1 115200 8N1, lệnh AT (đường này đã dùng để đọc VCOM:
  `main`/`metalio_vcom.cc`).
- Dữ liệu: I2S, ESP là **slave** (chip Bluetooth cấp clock), 16 kHz, khe
  32 bit stereo; mẫu thu dịch phải 12 bit rồi kẹp về 16 bit.
- Mode 1 "âm thanh tại máy": `AT+RX=2`, chờ 700 ms, `AT+MODE=1`, đáp
  `SET MODE 1` (chờ tối đa 1 s). Loa qua ampli trên máy + mic đưa về ESP.
- Mode 2 phát ra tai nghe/loa Bluetooth, mode 3 nhận nhạc từ điện thoại — để sau.
- Chưa rõ trong tài liệu hãng: lệnh tăng âm lượng (`AT+VOLUP` chưa xác nhận),
  mode 4 ngủ sâu (chưa ai tích hợp).

**Việc cần làm**
1. BSP `metalio_audio`: một chủ duy nhất của UART1 (dùng chung với đọc VCOM:
   gom vào một tác vụ, có khóa), bật mode 1, I2S slave thu/phát, hàng đợi thu
   (ring buffer PSRAM) và hàng đợi phát.
2. Âm lượng bằng phần mềm (nhân hệ số trước khi phát) cho tới khi biết lệnh AT;
   mức âm lượng trong Cài đặt.
3. Nguồn: tắt hẳn đường âm thanh khi không dùng và khi vào chế độ chờ (chip
   Bluetooth dùng chung nguồn; mode 4 chưa có nên cắt nguồn như hãng).
4. Codec Opus (component `78/esp-opus-encoder`, hãng đang dùng): cần cho
   xiaozhi; Gemini/ChatGPT dùng PCM thô.
5. Ứng dụng thử "Ghi âm": giữ để ghi 10 s, thả để nghe lại; hiện mức âm; ghi
   file WAV lên thẻ để nghe trên máy tính.
6. Biểu tượng "mic đang bật" trên thanh trạng thái mỗi khi thu.

**Xong khi**: ghi/phát rõ trên máy, không rè khi màn đang vẽ, dòng tiêu thụ
khi tắt âm thanh như trước (đo), chế độ chờ vẫn chạy đúng.

---

## 2. Trợ lý AI

### Kiến trúc
Một lớp chung `AiProvider` để giao diện không phụ thuộc nhà cung cấp:
- `TextAsk(câu hỏi, ngữ cảnh)` → trả lời dạng chữ (stream được thì stream).
- `VoiceSession`: bắt đầu / gửi âm thanh mic / dừng nói; nhận chữ nhận dạng,
  chữ trả lời, âm thanh trả lời; trạng thái rảnh / kết nối / nghe / nói / lỗi.
- Công cụ thiết bị (tool/function calling, MCP với xiaozhi): đọc trang đang
  mở, đoạn đang chọn, thêm ghi chú, tra từ điển, đặt hẹn giờ Pomodoro, mở sách.
  **Không bao giờ** cho AI gọi: OTA, đặt lại, đổi key, xóa dữ liệu.

### Nhà cung cấp
| | Chữ | Giọng nói | Cách nối |
| --- | --- | --- | --- |
| **Xiaozhi (mặc định)** | có (qua phiên) | có | OTA/kích hoạt rồi WebSocket; Opus 16 kHz lên, Opus xuống |
| Gemini (key người dùng) | REST `generateContent` | Gemini Live (WebSocket, PCM 16 kHz lên, 24 kHz xuống) | trực tiếp từ máy |
| ChatGPT (key người dùng) | REST (Chat Completions / Responses) | Realtime API (WebSocket, PCM) | trực tiếp từ máy |
| Claude (key người dùng) | Messages API (stream SSE) | mượn nhận dạng + đọc giọng của Gemini/ChatGPT | trực tiếp từ máy |

**Xiaozhi** (giao thức của xiaozhi-esp32; firmware hãng đã có bản cài đặt:
`main/infra/protocols/websocket_protocol.cc`, `mqtt_protocol.cc`, `mcp/`):
1. Gọi địa chỉ OTA (mặc định của xiaozhi: `https://api.tenclass.net/xiaozhi/ota/`)
   với địa chỉ MAC/UUID máy; lần đầu nhận **mã kích hoạt 6 số** → hiện trên
   màn, người dùng nhập ở xiaozhi.me để gắn máy vào tài khoản.
2. Sau khi gắn: nhận địa chỉ WebSocket + token; gửi `hello` (Opus, 16 kHz,
   1 kênh, khung 60 ms), nhận `hello` của server (sample rate trả về).
3. Nói: `listen start` (chế độ giữ để nói) → gửi khung Opus → `listen stop`;
   nhận `stt`, `llm`, `tts` (start / sentence / stop) và Opus để phát.
4. Công cụ thiết bị qua `mcp` (JSON-RPC) như bảng trên.
5. Server: xiaozhi.me công cộng (đã chốt). Mô hình AI (Qwen, DeepSeek...) và
   giọng chọn trên trang xiaozhi.me, không phải trên máy. Ô "Địa chỉ server"
   trong Cài đặt nâng cao để đổi sau nếu cần; không làm server riêng.

**Key của người dùng**
- Nhập key: bàn phím trên máy quá chậm cho key dài → thêm trang "Trợ lý AI"
  vào trang web chuyển sách qua Wi-Fi (`book_server.cc`) để dán key từ điện
  thoại/máy tính; bàn phím trên máy vẫn dùng được.
- Lưu: NVS. **Không** mã hóa NVS vì cần ghi eFuse (đã cấm). Key không bao giờ
  vào log, URL hay file trên thẻ; màn hình chỉ hiện 4 ký tự cuối; nút "Xóa key".
- TLS kiểm chứng chứng chỉ (bundle chứng chỉ gốc của ESP-IDF), không tắt kiểm tra.
- Chọn mô hình: mặc định bản nhanh/rẻ của từng hãng, đổi được trong Cài đặt.
- Claude không có giọng nói gốc. Chữ: giải thích / dịch / tóm tắt đoạn chọn,
  hỏi đáp bằng bàn phím. Giọng nói (đã chốt: mượn giọng): mic → nhận dạng lời
  bằng Gemini hoặc ChatGPT → câu chữ gửi Claude (Messages API, stream) → câu trả
  lời đọc bằng giọng của Gemini hoặc ChatGPT, đọc từng câu khi stream về để bớt
  chờ. Cài đặt có ô "Giọng cho Claude: Gemini / ChatGPT" (chỉ hiện hãng đã có
  key). Chậm hơn giọng gốc vì qua 3 bước.

### Giao diện
- Cài đặt › Trợ lý AI: nhà cung cấp (Xiaozhi / Gemini / ChatGPT / Claude),
  trạng thái kích hoạt xiaozhi, key và mô hình cho từng hãng, âm lượng, đọc
  trả lời bằng giọng (bật/tắt).
- Màn Trợ lý: giữ BOOT hoặc nút "Giữ để nói" (giống hãng: giữ ~500 ms),
  thả để gửi; hội thoại chia trang (màn e-ink không cuộn), vẽ lại phần thay đổi.
- Trong trình đọc: thanh chọn chữ và menu đọc có "Giải thích / Dịch / Tóm tắt"
  (dùng `TextAsk`, nhà cung cấp đang chọn).
- Phiên giữ ~60 s sau lượt cuối rồi đóng Wi-Fi/âm thanh để tiết kiệm pin.

### Các bước
1. Phần chữ trước (không cần chức năng 1): lớp `AiProvider`, Gemini / ChatGPT /
   Claude REST, trang dán key, "Giải thích / Dịch / Tóm tắt" trong trình đọc.
2. Xiaozhi: OTA + kích hoạt, WebSocket, Opus, giữ để nói, phát trả lời, MCP.
3. Gemini Live và ChatGPT Realtime cho giọng nói.
3b. Giọng cho Claude: nhận dạng lời và đọc trả lời bằng Gemini/ChatGPT (REST),
    nối với Claude Messages API stream.
4. Đo RAM trong và pin cho từng kiểu phiên; tắt sóng khi rảnh.

**Xong khi**: xiaozhi kích hoạt và nói chuyện được; mỗi hãng có key trả lời
được câu hỏi từ trình đọc; rút mạng giữa chừng không treo máy; key không lộ trong log.

---

## 3. Chạy ứng dụng từ thẻ nhớ

Có hai đường; đề xuất **Lua trước**.

| | A. Lua 5.4 "smudge" (từ xteink-pokemon-game, gốc CrossSmudge, MIT) | B. ELF của hãng (`tools/elf_app`, ABI `xz_app_api_t`) |
| --- | --- | --- |
| Có sẵn | **54 app** (2048, cờ caro, sudoku, solitaire, minesweeper, Pomodoro...), bộ chạy ~2.800 dòng | 11 app (máy tính, lịch, Pomodoro, ghi âm, mê cung nghiêng máy...) |
| An toàn | Có sandbox: app chỉ đọc/ghi thư mục của nó | **Không sandbox**: mã máy chạy chung với firmware |
| Công sức | Port bộ chạy Lua + ánh xạ API vẽ lên bộ vẽ của inkdesk | Viết lại toàn bộ API widget (hãng làm trên LVGL, inkdesk không dùng LVGL) |
| Tốc độ | Đủ cho game bài/bàn cờ | Nhanh nhất |

**Việc cần làm (Lua)**
1. Thêm thư viện Lua 5.4 và `LuaRunner` (giới hạn bộ nhớ trên PSRAM, ví dụ
   2 MB/app như X4 Pro; biên dịch sẵn bytecode vào thư mục cache).
2. Ánh xạ API `smudge.*`: vẽ chữ/hình lên framebuffer 684x1216 (16 mức xám;
   app viết cho 1 bit, 480x800 → căn giữa hoặc phóng to theo từng app), làm mới
   màn (nhanh / sạch), chạm, phím BOOT = Quay lại, phím âm lượng.
3. Thư mục: `/sd/.inkdesk/apps/<id>/` với `manifest.json`; đọc cả
   `/.crosspoint/apps/` để thẻ dùng chung với Xteink vẫn chạy.
4. Danh sách "Ứng dụng" trong tab Khám phá (biểu tượng, tên, hướng dẫn chơi).
5. Cửa hàng app: tải từ thư mục `apps/` trên GitHub qua Wi-Fi (như X4).
6. Giả lập trên PC (tools/sim) chạy được app để thử không cần nạp.

**Việc cần làm (ELF của hãng — đã chốt 29/11/2026: làm cả hai, Lua trước rồi ELF)**
1. Bộ nạp: component `elf_loader` (của Espressif, esp-iot-solution, Apache-2.0;
   hãng dùng bản đã chỉnh trong `components/elf_loader`) — kiểm manifest,
   kích thước, SHA256, target `esp32s31`, `XZ_APP_ABI_VERSION == 1`, nạp và
   relocate từ thẻ, không giữ cả gói trong RAM.
2. Viết lại bảng hàm `xz_app_api_t` (`main/business/app_store/app_api.h` của hãng)
   trên bộ vẽ của inkdesk thay vì LVGL: label, button, set_text, set_style,
   container, input + bàn phím, progress, drawing (vùng vẽ trắng đen), thông
   báo, hẹn giờ (tối đa 8), lưu trữ riêng (32 khóa x 16 KiB), giữ thức, gia
   tốc kế, rung, phát/ghi âm (cần chức năng 1). Hàm nào chưa có thì để trống và
   không bật bit năng lực tương ứng — app của hãng tự kiểm.
3. Vòng đời: gọi `app_main`, mọi callback chạy trên luồng giao diện, Quay lại
   do app xử lý trước, khi thoát dừng âm thanh/hẹn giờ/gia tốc kế rồi gọi
   `on_exit` một lần.
4. Thư mục và danh sách: ELF cài vào thư mục app trên thẻ (theo bố cục của hãng
   để dùng lại kho app của họ), hiện chung danh sách "Ứng dụng" với app Lua,
   có nhãn "app gốc".
5. **An toàn**: ELF là mã máy chạy chung với firmware, **không có sandbox**.
   Lần đầu mở một app ELF hỏi xác nhận; chỉ cài từ nguồn tin cậy; SHA256 chỉ
   kiểm toàn vẹn, không kiểm người phát hành. App làm treo máy thì lần khởi
   động sau không tự mở lại app đó.
6. Thử với 11 app của hãng: máy tính, đổi đơn vị, lịch, đổi cơ số, Pomodoro,
   ghi âm, mê cung nghiêng máy...; ghi lại app nào chạy được.

Ước lượng mục 3 tăng lên **4-6 tuần** (Lua 2-3 tuần, ELF thêm 2-3 tuần).

**Xong khi**: 5 app Lua tiêu biểu chạy đúng trên máy (2048, caro, sudoku,
solitaire, Pomodoro) và ít nhất máy tính, lịch, Pomodoro bản ELF của hãng chạy
được; app lỗi chỉ hiện thông báo, không làm sập firmware (riêng ELF: không đảm
bảo được, chỉ giảm thiểu).

---

## 4. Giả lập game

**Phạm vi** (đã chốt): chỉ Game Boy và Game Boy Color — Peanut-GB (Game Boy,
MIT) và Walnut-CGB (Game Boy Color, MIT), đã chạy tốt trên X4 Pro trong
xteink-pokemon-game. Không làm NES hay máy khác. **Không kèm ROM**: người dùng chép ROM của
mình vào `/sd/games`.

**Màn hình** (điểm khó; ghi chú nghiên cứu: pokemon-src
`docs/development/metalio-e-ink4-plus.md`):
- Khung 160x144 phóng 4 lần = 640x576, đặt giữa màn; phần dưới là phím chạm.
- Giai đoạn 1: vẽ lại vùng game bằng waveform nhanh của EPDiy (DU/A2), mục tiêu
  4-6 hình/giây, làm sạch định kỳ — chơi được game nhập vai/xếp hình.
- Giai đoạn 2 (nghiên cứu): quét từng điểm ảnh kiểu InkBoy/PaperBoy, ước lượng
  ~30 lần quét/giây vì màn không có bộ điều khiển (CPU tự điều khiển từng điểm
  qua EPDiy). **Rủi ro**: lưu ảnh trên màn hoặc hỏng màn khi chạy waveform
  tự chế lâu dài → thử ngắn, có làm sạch, có nút tắt, đo trước khi bật mặc định.
- Mức xám: Game Boy 4 mức; GBC phối 16 mức xám (dither) như bản X4.

**Điều khiển**: phím chạm D-pad + A/B/Start/Select dưới hình; phím âm lượng;
tay cầm BLE (gamepad HID) sau.
**Tiếng**: APU Game Boy → loa (cần chức năng 1), bật/tắt được.
**Lưu**: pin-save (`.sav`) và lưu nhanh (`.state`) trên thẻ; tự lưu khi vào
chế độ chờ.
**CPU**: lõi giả lập một nhân, vẽ màn nhân kia; tắt Wi-Fi khi chơi.

**Các bước**
1. Port lõi + thư viện game (danh sách ROM, yêu thích, gần đây) trên giả lập PC.
2. Trên máy: giai đoạn 1 màn hình, phím chạm, lưu.
3. Tiếng.
4. Nghiên cứu giai đoạn 2 trên một vùng nhỏ, đo, rồi mới quyết.

**Xong khi**: Pokémon Red/Gold chơi được ở tốc độ đầy đủ (giả lập 100%), màn
4-6 hình/giây không để lại bóng sau khi làm sạch, lưu/tải không mất.

---

## Cần bạn quyết định

1. ~~Xiaozhi: xiaozhi.me hay tự dựng server?~~ **Đã chốt 29/11/2026: dùng
   server công cộng xiaozhi.me** (tài khoản và mã kích hoạt ở xiaozhi.me, giọng
   nói đi qua server của họ). Ô "Địa chỉ server" trong Cài đặt nâng cao vẫn giữ
   để sau này đổi được, nhưng không làm server riêng.
2. ~~Claude và giọng nói?~~ **Đã chốt 29/11/2026: mượn giọng.** Nói với Claude
   = nhận dạng giọng (lời → chữ) và đọc trả lời (chữ → giọng) bằng Gemini hoặc
   ChatGPT, nên cần thêm key của một trong hai hãng đó; không có key nào thì
   Claude chỉ dùng chữ.
3. ~~Định dạng app?~~ **Đã chốt 29/11/2026: làm cả Lua và ELF của hãng** (Lua
   trước, ELF sau).
4. ~~Giả lập?~~ **Đã chốt 29/11/2026: chỉ Game Boy và Game Boy Color.** NES và
   máy khác không nằm trong kế hoạch này.

Tất cả 4 điểm đã chốt; bước tiếp theo là đưa kế hoạch vào ROADMAP.md (Phase 3,
Phase 5 và sửa "Open decisions" mục 3).
