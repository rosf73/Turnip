# Turnip

시판 휴머노이드 로봇의 제어 기판을 ESP32-S3로 교체해, 표정을 표시하고 음성으로 대화하는 로봇으로 개조하는 프로젝트다. 펌웨어는 ESP-IDF(C)로 작성한다.

## Git policy

- push하기 전에 반드시 사용자에게 확인받는다. 이전에 받은 승인을 다음 push에 적용하지 않는다.
- commit 메시지는 한 줄로 간결하게 쓴다. (예: `add docs`, `update display module`)

## 구조

- `main/main.c`: 초기화와 메인 루프 (동작 흐름만 둔다)
- `main/board_pins.h`: 핀 번호
- `main/display.c`: LCD 초기화와 그리기 함수
- `main/face.c`: 표정과 눈 깜빡임
- `main/mic.c`: 마이크 입력
- `main/led.c`: 온보드 RGB LED
- `main/remote.c`: 리모컨 신호를 버튼 코드로 해석
- `main/remote_actions.c`: 리모컨 버튼별 동작 함수
- `main/voice_level.c`: 음량을 입 크기와 LED 밝기로 변환
- `tests/`: 모듈별로 따로 플래시하는 테스트 앱 (예: `idf.py -C tests/mic_record -p COM3 flash`)
- `sdkconfig.defaults`: 보드 설정 (플래시 16MB, Octal PSRAM 8MB)
- `docs/power-wiring-map.md`: 현재 배선 상태
- `docs/parts-order.md`: 부품 주문 현황
- `docs/parts-and-roadmap.md`: 부품 후보 비교와 작업 순서
- `docs/remote-controller.md`: 리모컨 버튼별 기능과 신호

## 빌드

칩 종류가 `sdkconfig.defaults`에 없으므로, 저장소를 새로 받으면 target을 먼저 지정한다.

```bash
idf.py set-target esp32s3
idf.py build
```

## 하드웨어 주의 사항

- GPIO35 ~ 37은 PSRAM이 사용하므로 쓰지 않는다.
- GPIO0, 3, 45, 46은 부팅 동작에 영향을 주는 스트래핑 핀이므로 피한다.
- 핀 번호, 부품 모델, 극성을 임의로 가정하지 않는다. 문서에 없으면 사용자에게 묻는다.
- 핀 배치를 바꾸면 `main/board_pins.h`와, 같은 핀을 쓰는 `tests/` 앱과, `docs/power-wiring-map.md`를 함께 고친다.

## 문서 규칙

- `docs/power-wiring-map.md`에는 배치맵만 기록한다. 연결하지 않은 모듈은 "미연결"로 적고, 연결하면 실제 핀 번호로 바꾼다.
- `docs/parts-order.md`의 구매결과는 파일 머리말에 적힌 표기 규칙을 따른다. 산 부품에는 "완료" 대신 제품 이름과 사양을 적고 "(필수)"를 뺀다.
