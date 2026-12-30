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
- `main/offline.c`: 대화하지 않을 때의 행동 (두리번거리기, 졸기, 깨기, 연결 없음 표시)
- `main/mic.c`: 마이크 입력. 사람의 말을 PC의 STT로 전달한다. 로봇이 소리에 직접 반응하는 것은 `wake.c`뿐이다. `talk.c`만 쓴다
- `main/wake.c`: 잠든 동안 가까이에서 크게 부르는 소리를 알아낸다 (PC 없이도 동작)
- `main/net.c`: Wi-Fi 연결. 집 Wi-Fi가 없으면 등록한 다른 Wi-Fi(회사, 핫스팟 등)에 연결한다. PC를 찾은 Wi-Fi를 집으로 보고, 다른 Wi-Fi를 쓰는 동안 5분마다 집이 잡히는지 찾아 돌아간다. Wi-Fi 이름은 로그에도 출력하지 않는다
- `main/known_wifi.c`: 아는 Wi-Fi 목록. 휴대폰으로 등록한 것과 어느 것이 집인지를 보드에 저장한다
- `main/wifi_setup.c`: Wi-Fi 등록 도구. 휴대폰 앱이 블루투스로 보낸 이름과 비밀번호를 받는다. 이름과 비밀번호는 로그에도 출력하지 않는다
- `main/tailnet.c`: 집 밖에서 Tailscale로 집 PC에 가는 길. 집에서는 켜지 않는다
- `main/wifi_secrets.h`: 없어도 된다. Wi-Fi를 프로그램에 직접 넣을 때만 쓴다. 커밋하지 않고, 내용을 읽거나 출력하지 않는다
- `main/link.c`: PC 찾기, 연결 유지, 메시지 주고받기 (메시지 형식은 `pc/server.py`에 있다)
- `main/pair.c`: 연결한 상대가 우리 PC인지 확인한다. 로봇과 PC가 같은 키를 갖고 있어야 연결된다
- `main/link.key`: 그 키. 처음 빌드하거나 서버를 켤 때 저절로 생긴다. 커밋하지 않고, 내용을 읽거나 출력하지 않는다. 지우거나 PC를 바꾸면 펌웨어를 다시 올려야 한다
- `main/talk.c`: 마이크를 켜고 끄며, PC가 원할 때(이름을 기다릴 때, 들을 때, 생각할 때) 소리를 보내고, 대화 중 표정을 정한다
- `main/voice.c`: PC가 보낸 목소리를 스피커로 재생하고, 소리 크기로 입 모양을 정한다. 연결이 끊겼을 때 할 말도 미리 받아 둔다
- `main/volume.c`: 음량 단계(0 ~ 10)를 바꾸고 저장하며, 바뀌었다고 로봇 혼자 말한다
- `main/sounds/`: 로봇이 혼자 하는 말의 소리 파일. `pc/make_sounds.py`로 만든다
- `main/high_pass.h`: 마이크 값의 느린 출렁임을 없애는 필터
- `main/lottery.c`: 로또 추첨 화면. `tools.c`의 첫 번째 도구다
- `main/tools.c`: 빠른 도구 사용 모드. 2x2 메뉴와 리모컨 조작. 말로 시킨 도구도 여기서 연다. 새 도구는 `s_places`에, 말로도 시키려면 `pc/server.py`의 `tools_for()`에도 추가한다
- `main/led.c`: 온보드 RGB LED
- `main/remote.c`: 리모컨 신호를 버튼 코드로 해석
- `main/remote_actions.c`: 친구 모드(얼굴과 대화)에서 리모컨 버튼별 동작 함수
- `tests/`: 모듈별로 따로 플래시하는 테스트 앱 (예: `idf.py -C tests/mic_record -p COM3 flash`)
- `pc/server.py`: 로봇과 연결해 대화하는 PC용 서버 (이름 알아듣기, 듣기, 생각하기, 말하기)
- `pc/stt.py`: 녹음 파일을 글자로 바꾸는 PC용 스크립트
- `pc/tts.py`: 턴입의 목소리. 글자를 소리로 바꾼다. 서버에서는 로봇 스피커로, `chat.py`에서는 PC 스피커로 나온다
- `pc/make_sounds.py`: `main/sounds/`의 소리 파일을 만든다. 말이나 목소리를 바꿨을 때만 실행한다
- `pc/chat.py`: 로컬 LLM(Ollama)으로 턴입과 대화하는 PC용 스크립트
- `pc/persona.md`: 턴입의 성격과 말투
- `pc/knowledge.py`: 질문과 의미가 가까운 지식 문단과, 상황에 어울리는 옛말을 찾는다
- `pc/memory.py`: 로봇과 나눈 대화를 저장하고, 일기와 친구에 대한 사실로 정리해 다음 대화에 꺼내 준다
- `pc/knowledge/turnip/`: 턴입에 대한 사실(캐릭터 설정, 몸과 부품, 사용법). 나머지 `pc/knowledge/`는 커밋하지 않는다
- `pc/.venv`, `pc/models`, `pc/ollama`: 내려받은 패키지, 모델, 실행 파일. 커밋하지 않는다
- `sdkconfig.defaults`: 보드 설정 (플래시 16MB, Octal PSRAM 8MB). 시험 앱도 함께 쓴다
- `main/sdkconfig.defaults`: 턴입에만 쓰는 설정 (블루투스, 프로그램 구역). 고치면 `sdkconfig`를 지우고 다시 빌드해야 적용된다
- `partitions.csv`: 플래시 구역 나누기 (프로그램 4MB). `nvs`의 위치를 바꾸면 음량, 등록한 Wi-Fi, Tailscale 등록이 지워진다
- `docs/power-wiring-map.html`: 배선 지도. 지금 배선과 만능기판의 구멍별 자리를 그린다. 브라우저로 연다
- `docs/soldering-layout.md`: 몸통 안의 납땜 배치 초안 (만능기판 구멍, 연결표, 암 핀헤더)
- `docs/soldering-checklist.md`: 전원부와 부품 납땜 순서, 단계마다 확인할 것
- `docs/parts-order.md`: 부품 주문 현황
- `docs/parts-and-roadmap.md`: 부품 후보 비교와 작업 순서
- `docs/remote-controller.md`: 리모컨 버튼별 기능과 신호
- `docs/knowledge-base.md`: 턴입의 지식(RAG)과 기억 방향

## 빌드

칩 종류가 `sdkconfig.defaults`에 없으므로, 저장소를 새로 받으면 target을 먼저 지정한다.

```bash
idf.py set-target esp32s3
idf.py build
```

**USB를 꽂거나 플래시하기 전에 로봇의 전원 스위치를 끈다.** 배터리와 USB 전원이 동시에 들어가면 안 된다.

이 PC에서는 `.\flash` 하나로 ESP-IDF 환경 준비, 빌드, 플래시(COM3)를 한 번에 한다. `.\flash monitor`는 로그까지 보여 주고, `.\flash -C tests/speaker`는 테스트 앱을 올린다.

Wi-Fi는 휴대폰 앱으로 등록한다. (2.4GHz만 지원) 등록한 것이 없으면 오프라인 턴입으로 동작한다. 등록하는 방법과 밖에서 쓰는 방법은 `docs/parts-and-roadmap.md`의 "외부 연결"에 있다. 앱을 쓰지 않으려면 `main/wifi_secrets.example.h`를 `main/wifi_secrets.h`로 복사해 이름과 비밀번호를 적는다.

PC용 스크립트는 처음 한 번만 환경을 만든다.

```bash
python -m venv pc/.venv
pc/.venv/Scripts/python -m pip install -r pc/requirements.txt
```

턴입의 서버는 이렇게 켠다. 끝내려면 Ctrl+C를 누른다.

```bash
pc/.venv/Scripts/python pc/server.py
```

Ollama는 [GitHub 릴리스](https://github.com/ollama/ollama/releases)의 `ollama-windows-amd64.zip`을 `pc/ollama`에 풀고, AMD GPU용 `ollama-windows-amd64-rocm.zip`을 같은 폴더에 덮어 푼다. (확인한 버전: v0.40.24) 모델은 스크립트가 처음 실행될 때 받는다.

## 하드웨어 주의 사항

- GPIO35 ~ 37은 PSRAM이 사용하므로 쓰지 않는다.
- GPIO0, 3, 45, 46은 부팅 동작에 영향을 주는 스트래핑 핀이므로 피한다.
- 스위치를 켠 채로 ESP32의 USB를 꽂지 않는다. 배터리로 켤 때는 ESP32의 5V 핀에 아무것도 연결하지 않는다.
- 핀 번호, 부품 모델, 극성을 임의로 가정하지 않는다. 문서에 없으면 사용자에게 묻는다.
- 핀 배치를 바꾸면 `main/board_pins.h`와, 같은 핀을 쓰는 `tests/` 앱과, `docs/power-wiring-map.html`을 함께 고친다.

## 대화 데이터

- 녹음, 받아 적은 글, 대화 원본, 요약, 기억은 모두 로컬에만 저장한다. 커밋하거나 외부 서비스로 보내지 않는다.
- `pc/memory/`에는 실제 대화가 들어 있다. 읽거나 출력하지 않는다(스크립트로도). 시험할 때는 `Memory`에 다른 폴더를 주고 지어낸 대화를 쓴다.
- 턴입을 부르지 않은 말은 출력하거나 저장하지 않고 바로 버린다.
- 문서, 코드, 커밋 메시지에 실제 대화 내용을 예시로 쓰지 않는다.

## 문서 규칙

- 배선이나 부품, 표정이 바뀌면 `pc/knowledge/turnip/body.md`도 함께 고친다. 턴입이 이 내용으로 자기 몸을 설명한다.
- 사용 방법(버튼, 모드, 도구, 대화 방식)이 바뀌거나 새로 생기면 `pc/knowledge/turnip/usage.md`에도 기록한다. 턴입이 자기 사용법을 모두 알고 있어야 한다.
- `docs/power-wiring-map.html`에는 배치맵만 기록한다. 연결하지 않은 모듈은 "미연결"로 적고, 연결하면 실제 핀 번호로 바꾼다. 그림과 표는 파일 안의 `NETS`와 `MODULES`에서 만들어지므로 그 두 곳만 고친다.
- `docs/parts-order.md`의 구매결과는 파일 머리말에 적힌 표기 규칙을 따른다. 산 부품에는 "완료" 대신 제품 이름과 사양을 적고 "(필수)"를 뺀다.
