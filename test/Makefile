# test/Makefile — ホストビルド

CXX      = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -I../src -I. -DARDUINO=0 -DAZARAC_TESTING=1 -DAZARAC_LANG_JA=1 -DAZARAC_LANG_EN=1 -MMD -MP

# --- Static Analysis and Coverage ---
# -Wconversion / -Wsign-conversion はビット演算を多用する組み込み向けコードでは修正コストが見合わないため使わない。
# -Wshadow は有効（実害のあるシャドウイングを検出するため）。
ANALYSIS_CXXFLAGS = $(CXXFLAGS) -Wpedantic -Wshadow -Wnull-dereference -Wdouble-promotion -Wformat=2 -Werror
COVERAGE_FLAGS    = -O0 -fprofile-arcs -ftest-coverage
# check / check-xml で共有する cppcheck オプション（ドリフト防止）。
# uninitMemberVarNoCtor は POD 集約体を memset + placement new で扱う設計（Mt43Data/Mt44Data の payload 共用体、Dedup.h のキー構造体）で常に誤検知になるため抑制する（実測 24 件はすべて手書き集約体と test/ のベンチ・ファズ構造体。生成定義テーブルには出ない）。
# -D__CPPCHECK__ は cppcheck 自身を識別させる定義で、avr-g++ 専用の tools/avr_layout_probe.cpp の #error ガードを解析時だけ無効化する。
# 抑制（--suppress=preprocessorErrorDirective:...）だと同じファイルに後から入る本物の #error も隠れるため、定義で外す。
CPPCHECK_OPTS = --enable=warning,performance,portability --check-level=exhaustive --inline-suppr --suppress=missingIncludeSystem --suppress=*:doctest.h --suppress=uninitMemberVarNoCtor --error-exitcode=1 --std=c++17 -D__CPPCHECK__ -I../src -I. -DAZARAC_NANKAI_MAX_PAGES=63 ../src .

# MinGW-w64 bin path (opt-in; set on the command line if g++ is not on PATH,
# e.g. make MINGW64_BIN=C:\mingw64\bin)
MINGW64_BIN ?=

# OS detection
ifeq ($(OS),Windows_NT)
  TEST_BIN   = run_tests.exe
  RUN_PREFIX =
  RM         = rm -f
  ifneq ($(MINGW64_BIN),)
    ifneq ($(wildcard $(MINGW64_BIN)/g++.exe),)
      export PATH := $(MINGW64_BIN);$(PATH)
    endif
  endif
  # /dev/null fallback — レシピは MSYS sh で実行されるため POSIX の /dev/null を使う。
  # NUL は cmd.exe のデバイス名で、sh ではリテラルの NUL ファイルが生成される（test/NUL の原因）。
  DEVNULL = /dev/null
  # メモリ割り当て増加: 256MBスタック + 512MBヒープ (MinGW)
  LDFLAGS = -Wl,--stack,268435456 -Wl,--heap,536870912
else
  TEST_BIN   = run_tests
  RUN_PREFIX = ./
  RM         = rm -f
  LDFLAGS =
  # /dev/null fallback — Linux/macOS では /dev/null
  DEVNULL = /dev/null
endif

# STATIC=1: libstdc++ / libgcc を静的リンクする。
# MinGW の一部の環境では、動的リンクしたテストバイナリが起動時に 0xC0000139
# （エントリポイント未解決）で落ち、テストが 1 件も実行されない（出力なし・exit 127）。
# その場合は `make -C test run STATIC=1` を使う。Linux CI では不要。
ifdef STATIC
  LDFLAGS += -static
endif

# Optimization profile: make RELEASE=1 for -Os (smaller code, no debug symbols)
ifdef RELEASE
  CXXFLAGS += -Os -fdata-sections -ffunction-sections
  LDFLAGS += -Wl,--gc-sections
else
  CXXFLAGS += -g
endif

# Test sources (機能別ディレクトリ)
TEST_SRCS = \
	test_main.cpp \
	core/test_core.cpp \
	core/test_message_struct.cpp \
	core/test_time_equivalence.cpp \
	core/test_macro_disabled.cpp \
	framer/test_framer.cpp \
	internal/test_dcx_helper_b4.cpp \
	internal/test_dcx_helper.cpp \
	internal/test_avr_std_shim.cpp \
	internal/test_definition_labels.cpp \
	internal/test_dedup_window.cpp \
	json/test_json.cpp \
	json/test_json_dcx_b1b4.cpp \
	json/test_json_wellformed.cpp \
	json/test_json_utf8.cpp \
	integration/test_decoder_dcx.cpp \
	integration/test_parser.cpp \
	integration/test_wifi_client.cpp \
	integration/test_nankai.cpp \
	integration/test_nankai_e2e.cpp \
	integration/test_parser_clock.cpp \
	integration/test_error_handling.cpp \
	integration/test_time_resolution.cpp \
	integration/test_tsunami_list.cpp \
	integration/test_dcx_edge_cases.cpp \
	integration/test_azarashi_dcr.cpp \
	integration/test_azarashi_dcx.cpp \
	data/test_realdata_generated.cpp \
	data/test_realdata_anchors.cpp

# Library sources (src/ 配下の実装ファイル)
LIB_SRCS = \
	../src/Parser.cpp \
	../src/decoder/Decoder.cpp \
	../src/decoder/DecoderDcx.cpp \
	../src/decoder/DecoderQzqsm.cpp \
	../src/framer/UbxFramer.cpp \
	../src/framer/NmeaFramer.cpp \
	../src/json/JsonWriter.cpp \
	../src/json/JsonSerializer.cpp \
	../src/json/JsonSerializerDcx.cpp \
	../src/json/JsonSerializerQzqsm.cpp \
	../src/internal/DcxHelper.cpp \
	../src/internal/Dedup.cpp

# Object files - サブディレクトリの.oはそのまま保持、ライブラリはカレントに
TEST_OBJS = $(TEST_SRCS:.cpp=.o)
LIB_OBJS = $(notdir $(LIB_SRCS:.cpp=.o))
OBJS = $(TEST_OBJS) $(LIB_OBJS)

# VPATH for library sources
VPATH = ../src:../src/decoder:../src/framer:../src/json:../src/internal

# --- 同一ツリーでの並行 make 排他（監査 P2-1） ---
# この Makefile は全構成（既定 / run-lto / pgm-stub / macro / no-alloc）で同じ .o パスを共有するため、2 つの make が同時に走ると同一名の .o へ同時書き込みになる。
# リンク時に「lto1: Cannot open」「illegal relocation type」「file truncated」のような本来の原因と無関係な失敗になる（実測: 複数セッションの並行実行で再現）。
#
# 仕組み: ロック未保持のまま LOCKABLE な目標が呼ばれたら、scripts/with-make-lock.sh が
# mkdir でロックを取り、AZARAC_LOCK_HELD=1 を付けた make を再帰実行し、終了時に解放する。
# ロック処理を Make のレシピから外すのは、Windows の native make が複数行・非 ASCII の
# レシピを MSYS sh に渡す際に引用符を壊すため（make -C test run が起動前に失敗した）。
# AZARAC_LOCK_HELD はコマンドライン変数で MAKEFLAGS 経由で全ての再帰 make
# （run-lto / macro / test-no-alloc 等の内部呼び出し）へ自動伝播するため、サブ make
# がロックを取り直して自己デッドロックすることはない。迂回するなら
# `make AZARAC_LOCK_HELD=1 <target>`。
#
# ロック対象は test/ 配下の .o・バイナリと bench/avr/out を書く／消す目標。
# bench-dedup / bench-decode は test/bench/*.o を書くので、別プロセスの clean に消されないようここに含める。
# ただし同じ make 内の `-j2 bench-dedup bench-decode` はこのロックでは直列化されないため、衝突はスクリプト側のオブジェクト接頭辞（dedup_ / decode_）で防いでいる。
# test-time-irq は time_irq_test を書くので clean / run-lto と同時に走らないよう含める。
# bench（AVR 計測）は bench/avr/out を共有するので、並行する make bench 同士の衝突を防ぐため含める。
# test-macro-compile / test-macro-sizes は .macro_tmp を共有し、最後に丸ごと削除するので含める。
# macro / test-no-alloc は .macro_tmp を使わないが、内部で clean を呼び *.o を消す（macro は run も呼ぶ）ので含める。
#
# 残リスク: 強制 kill（SIGKILL/プロセスクラッシュ）では trap を実行できないためロックが残る。
# その場合は test/.make-lock を手動で削除する（スクリプトのエラーにも記載）。
LOCKABLE  :=              all run run-small-pages run-nankai-single-buffer run-dedup-off run-tsunami-labels-off run-lto run-lang-defaults run-lang-off clean \
             test-no-alloc pgm-stub macro fuzz fuzz-sanitize fuzz-libfuzzer decode dedup-realday \
             bench bench-dedup bench-decode test-time-irq test-macro-compile test-macro-sizes \
             compare-realdata coverage check check-xml check-strict-compile \
             avr-layout nmea-policy utf8-trim config-policies test-clock-idle
USER_GOALS := $(if $(MAKECMDGOALS),$(MAKECMDGOALS),all)
# 「ロック未保持」かつ「ユーザーが直接 LOCKABLE な目標を指定した」場合のみラップする。
NEED_LOCK := $(if $(AZARAC_LOCK_HELD),,$(filter $(LOCKABLE),$(USER_GOALS)))

ifneq ($(NEED_LOCK),)
.PHONY: lockwrap $(USER_GOALS)
MAKE_CMD := $(MAKE)
$(USER_GOALS):: lockwrap
lockwrap:
	@AZARAC_MAKE="$(MAKE_CMD)" bash scripts/with-make-lock.sh $(USER_GOALS)
endif

ifeq ($(NEED_LOCK),)

.PHONY: all clean run run-small-pages run-nankai-single-buffer run-dedup-off run-tsunami-labels-off run-lto run-lang-defaults run-lang-off fuzz fuzz-sanitize fuzz-libfuzzer decode dedup-realday bench bench-dedup bench-decode compare-realdata check check-xml check-strict-compile coverage test-no-alloc pgm-stub test-time-irq avr-layout nmea-policy utf8-trim

all: $(TEST_BIN)

# Rule to build the test binary
$(TEST_BIN): $(OBJS)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $^ -o $@ $(LDFLAGS)

# Pattern rules for test sources (サブディレクトリ対応)
integration/test_wifi_client.o: override CXXFLAGS += -Istub_arduino

%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) -c $< -o $@

run: all test-clock-idle utf8-trim config-policies definition-json l1s-archive
	$(RUN_PREFIX)$(TEST_BIN)

# update-definitions の信頼境界を跨ぐ JSON のスキーマと、描画時の stale/manual ヘッダ規則を検証する。
# azarashi は不要（stdlib のみ）なのでホストテストと同じゲートに含める。
.PHONY: definition-json
definition-json:
	$(PYTHON) -B scripts/test_definition_json.py

# compare-realdata が使う .l1s 読み取りの検証。実データは CI に無いので、実電文から組み立てたアーカイブで確かめる。
.PHONY: l1s-archive
l1s-archive:
	$(PYTHON) -B scripts/test_l1s_archive.py

# 縮小バジェット経路の検証（既定は 63 = 仕様最大）。打ち切りを含む MAX_PAGES
# 依存の分岐を通すため -B で全体を再ビルドする。CXXFLAGS_EXTRA は依存関係に
# 載らないため、-B で作った .o を残すと既定構成と混在して以降の run が
# 再ビルドされない（= 縮小構成のまま「既定を検証した」と誤認する）か、
# check-strict-compile 後に混在リンクして落ちる。必ず clean する。
run-small-pages:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_NANKAI_MAX_PAGES=8" run; status=$$?; $(MAKE) clean; exit $$status

# 省メモリ構成（AZARAC_NANKAI_BUFFERS=1）で実警報が訓練より優先されることを検証する。
# 対象の回帰テストはこのマクロが 1 のときだけコンパイルされる。
# CXXFLAGS_EXTRA は依存関係に載らないため -B と事後の clean が必須。
run-nankai-single-buffer:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_NANKAI_BUFFERS=1" run; status=$$?; $(MAKE) clean; exit $$status

# dedup 無効構成でも全テストがコンパイル・実行できることを検証する。
# CXXFLAGS_EXTRA は依存関係に載らないため -B と事後の clean が必須。
run-dedup-off:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_ENABLE_DEDUP=0" run; status=$$?; $(MAKE) clean; exit $$status

# 津波通知ラベル無効構成（AVR プリセット相当 + EEW/震源も無効）でも全テストが通ることを検証する。
# コードは常に出てラベルだけが null になる経路を、ホストで実際に踏む。
run-tsunami-labels-off:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_TSUNAMI_NOTIFICATION_LABELS=0 -DAZARAC_ENABLE_EEW=0 -DAZARAC_ENABLE_HYPOCENTER=0" run; status=$$?; $(MAKE) clean; exit $$status

# リンク時最適化（LTO）の検証。
# -O2 と併用しないと LTO の codegen 経路がほぼ通らないため -O2 -flto で全体を再ビルドする。
# CXXFLAGS は依存関係に載らないので -B を使い、終了後は必ず clean する（既定 -O0 の .o と混在すると以降の run が再ビルドされない）。
# LTO は ODR 違反・インライン後の未定義動作をリンク時に顕在化させる。
# 型不一致系は GCC では既定で警告に留まり（例: Dedup.h / Dedup.cpp の配列長不一致）。
# 素の -flto では緑のままなのでこの 2 つだけ -Werror にする（-Werror 全体だと -O2 由来の無関係な警告で落ちる）。
run-lto:
	$(MAKE) -B CXXFLAGS="$(CXXFLAGS) -O2 -flto -Werror=lto-type-mismatch -Werror=odr" run; status=$$?; $(MAKE) clean; exit $$status

# 言語構成の検証。ライブラリ既定は JA=1 / EN=0 で、テスト既定（JA=1 / EN=1）とは
# 出力が変わる: 日本語版を持たない英語専用表が EN=0 で消える回帰は、テスト既定では
# 一切現れない（テスト既定では EN 表が生きているため）。両方を回して初めて
# 「既定構成でラベルが消える」型のバグを検出できる。
run-lang-defaults:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_LANG_JA=0 -DAZARAC_LANG_EN=1" run; s1=$$?; \
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_LANG_JA=1 -DAZARAC_LANG_EN=0" run; s2=$$?; \
	$(MAKE) clean; [ $$s1 -eq 0 ] && [ $$s2 -eq 0 ]

# 両言語無効、すなわちラベル表なし構成の検証。LBL() は "" になり、ラベル値は null になる。
# 値の一致を見るラベル検証は hasLabel が「キーが存在し null」を見る経路に切り替わる。
run-lang-off:
	$(MAKE) -B CXXFLAGS_EXTRA="-DAZARAC_LANG_JA=0 -DAZARAC_LANG_EN=0" run; status=$$?; $(MAKE) clean; exit $$status

# Fuzz target — FUZZ_ITERATIONS をargv[1]として渡す (argv[1] > getenv > default)
FUZZ_BIN = fuzz_decoder$(suffix $(TEST_BIN))
FUZZ_SRCS = fuzz/fuzz_decoder.cpp
FUZZ_OBJS = $(FUZZ_SRCS:.cpp=.o)
FUZZ_ITERATIONS ?= 10000

fuzz: $(FUZZ_BIN)
	./$(FUZZ_BIN) $(FUZZ_ITERATIONS)

$(FUZZ_BIN): $(FUZZ_OBJS) $(LIB_OBJS)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $^ -o $@ $(LDFLAGS)

# --- Fuzz with sanitizers (ASan/UBSan) ---
# 専用 obj dir (.fuzzsan/) を使う（既定の .o と混在させるとサニタイザ有り無しが混ざる）。
# -fno-sanitize-recover=all で UB 検出時に即 abort してゲート化する。
# CXXFLAGS は依存関係に載らないため実行後は clean する。ASan ランタイムが必要（CI の Linux が主ターゲット）。
FUZZ_SAN_TMP = .fuzzsan
FUZZ_SAN_BIN = fuzz_decoder_san$(suffix $(TEST_BIN))
FUZZ_SAN_FLAGS = -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
FUZZ_SAN_OBJS = $(addprefix $(FUZZ_SAN_TMP)/,$(notdir $(LIB_SRCS:.cpp=.o))) $(FUZZ_SAN_TMP)/fuzz_decoder.o

fuzz-sanitize:
	$(MAKE) $(FUZZ_SAN_BIN); b=$$?; if [ $$b -ne 0 ]; then $(MAKE) clean; exit $$b; fi; \
	./$(FUZZ_SAN_BIN) $(FUZZ_ITERATIONS); t=$$?; $(MAKE) clean; exit $$t

$(FUZZ_SAN_TMP):
	@mkdir -p $@

$(FUZZ_SAN_BIN): $(FUZZ_SAN_OBJS) | $(FUZZ_SAN_TMP)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_SAN_FLAGS) $^ -o $@ $(LDFLAGS) $(FUZZ_SAN_FLAGS)

$(FUZZ_SAN_OBJS): | $(FUZZ_SAN_TMP)

$(FUZZ_SAN_TMP)/fuzz_decoder.o: fuzz/fuzz_decoder.cpp
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_SAN_FLAGS) -c $< -o $@

$(FUZZ_SAN_TMP)/%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_SAN_FLAGS) -c $< -o $@

# --- Coverage-guided fuzz (libFuzzer, clang 専用) ---
# 専用 obj dir (.fuzzlf/) でサニタイザ構成を分離（.fuzzsan と同じ理由）。
# Windows は clang++ が無ければ SKIP（test-no-alloc の macOS スキップと同流儀）。
FUZZ_LF_TMP   = .fuzzlf
FUZZ_LF_BIN   = fuzz_libfuzzer$(suffix $(TEST_BIN))
FUZZ_LF_FLAGS = -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all
FUZZ_LF_TIME  ?= 120
CLANGXX       ?= clang++
FUZZ_LF_OBJS  = $(addprefix $(FUZZ_LF_TMP)/,$(notdir $(LIB_SRCS:.cpp=.o))) $(FUZZ_LF_TMP)/fuzz_libfuzzer.o

fuzz-libfuzzer:
	@command -v $(CLANGXX) >/dev/null 2>&1 || { echo "fuzz-libfuzzer: SKIP - $(CLANGXX) not found (Linux/CI target)"; exit 0; }; \
	$(MAKE) $(FUZZ_LF_BIN); b=$$?; if [ $$b -ne 0 ]; then $(MAKE) clean; exit $$b; fi; \
	mkdir -p fuzz/crashes; \
	./$(FUZZ_LF_BIN) -max_total_time=$(FUZZ_LF_TIME) -artifact_prefix=fuzz/crashes/ fuzz/corpus; t=$$?; $(MAKE) clean; exit $$t

$(FUZZ_LF_TMP):
	@mkdir -p $@

$(FUZZ_LF_BIN): $(FUZZ_LF_OBJS) | $(FUZZ_LF_TMP)
	$(CLANGXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_LF_FLAGS) $^ -o $@ $(LDFLAGS) $(FUZZ_LF_FLAGS)

$(FUZZ_LF_OBJS): | $(FUZZ_LF_TMP)

$(FUZZ_LF_TMP)/fuzz_libfuzzer.o: fuzz/fuzz_libfuzzer.cpp
	$(CLANGXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_LF_FLAGS) -c $< -o $@

$(FUZZ_LF_TMP)/%.o: %.cpp
	$(CLANGXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $(FUZZ_LF_FLAGS) -c $< -o $@

# Decode-to-JSON CLI tool (for azarashi comparison)
DECODE_BIN = decode_to_json
DECODE_SRCS = tools/decode_to_json.cpp
DECODE_OBJS = $(DECODE_SRCS:.cpp=.o)

decode: $(DECODE_BIN)

$(DECODE_BIN): $(DECODE_OBJS) $(LIB_OBJS)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $^ -o $@ $(LDFLAGS)

# Compare with azarashi (requires: pip install azarashi)
PYTHON ?= $(shell command -v python3 2>/dev/null || echo python)
COMPARE_ARGS ?=
compare-realdata: $(DECODE_BIN)
	$(PYTHON) scripts/compare_with_azarashi.py $(COMPARE_ARGS)

# Real-day reproduction of the duplicate filter's error rate (default capacity).
# realdata/ is .gitignore'd and absent from CI, so the input is optional.
DEDUP_REALDAY_BIN  = dedup_realday
DEDUP_REALDAY_SRCS = tools/dedup_realday.cpp
DEDUP_REALDAY_OBJS = $(DEDUP_REALDAY_SRCS:.cpp=.o)
REALDAY_INPUT ?= ../realdata/Q002_20240101.l1s

dedup-realday: $(DEDUP_REALDAY_BIN)
ifeq ($(wildcard $(REALDAY_INPUT)),)
	@echo "dedup-realday: SKIP - $(REALDAY_INPUT) not found"
else
	$(RUN_PREFIX)$(DEDUP_REALDAY_BIN) $(REALDAY_INPUT)
endif

$(DEDUP_REALDAY_BIN): $(DEDUP_REALDAY_OBJS) $(LIB_OBJS)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $^ -o $@ $(LDFLAGS)

# 定義テーブルの AVR フットプリント計測（test/bench/avr/autoresearch.sh）。
# avr-gcc / avr-libc とホストの g++ / python が必要。
# 入力は追跡済みの src/definition/*.h のみ。
bench:
	@bash bench/avr/autoresearch.sh

# dedup ベンチ（test/bench/run_dedup_bench.sh）。
# host の g++ だけで動き、入力は test/data/*.json のみ。
# NEW_RECALL / DUP_SUPPRESS / NANKAI_KEY_STABLE / PREAMBLE_KEY_STABLE をゲートし、失敗時は非 0 で終了する。
bench-dedup:
	@bash bench/run_dedup_bench.sh

# decode ベンチ（test/bench/run_decode_bench.sh）。
# host の g++ だけで動き、入力は test/data/*.json のみ。
# グループ別 DECODE_CYCLES_*（フレーミング＋デコード込みの 1 文あたりサイクル）を出力する。
# 値そのものはゲートせず、METRIC の diff で追跡する。
bench-decode:
	@bash bench/run_decode_bench.sh

# 実 avr-g++ で Nankai/dedup の ABI レイアウトを固定する（オブジェクトは残さない）。
# Nankai の 63 ページ構成と AVR プリセット 4 ページ構成の両方を見る。
avr-layout:
	avr-g++ -std=gnu++17 -Os -mmcu=atmega328p -fsyntax-only -I../src \
		-DAZARAC_ENABLE_NANKAI=1 -DAZARAC_NANKAI_MAX_PAGES=63 tools/avr_layout_probe.cpp
	avr-g++ -std=gnu++17 -Os -mmcu=atmega328p -fsyntax-only -I../src \
		-DAZARAC_ENABLE_NANKAI=1 -DAZARAC_NANKAI_MAX_PAGES=4 tools/avr_layout_probe.cpp
	avr-g++ -std=gnu++17 -Os -mmcu=atmega328p -fsyntax-only -I../src \
		-DAZARAC_ENABLE_NANKAI=1 -DAZARAC_NANKAI_MAX_PAGES=63 -DAZARAC_ENABLE_DCX_CAMF=1 tools/avr_layout_probe.cpp

# --- 新規コンパイル時ポリシーの実行検証 ---
# マクロで分岐が消えるため、構成ごとにビルドし直す（.o を共有せず直接リンクする）。
NMEA_PROBE_BIN = nmea_policy_probe
UTF8_PROBE_BIN = utf8_trim_probe

nmea-policy:
	$(CXX) $(CXXFLAGS) -o $(NMEA_PROBE_BIN) tools/nmea_policy_probe.cpp ../src/framer/NmeaFramer.cpp && ./$(NMEA_PROBE_BIN); s0=$$?; \
	$(CXX) $(CXXFLAGS) -DAZARAC_NMEA_STRICT_SVID=1 -o $(NMEA_PROBE_BIN) tools/nmea_policy_probe.cpp ../src/framer/NmeaFramer.cpp && ./$(NMEA_PROBE_BIN); s1=$$?; \
	$(CXX) $(CXXFLAGS) -DAZARAC_NMEA_STRICT_SVID=2 -DAZARAC_NMEA_REJECT_NONZERO_PADDING=1 -o $(NMEA_PROBE_BIN) tools/nmea_policy_probe.cpp ../src/framer/NmeaFramer.cpp && ./$(NMEA_PROBE_BIN); s2=$$?; \
	$(RM) $(NMEA_PROBE_BIN) $(NMEA_PROBE_BIN).exe $(NMEA_PROBE_BIN).d; \
	[ $$s0 -eq 0 ] && [ $$s1 -eq 0 ] && [ $$s2 -eq 0 ]

# --- Static Analysis ---
# 静的解析 (時間をかけた厳格なチェック)
check:
	@echo "Running cppcheck..."
	cppcheck $(CPPCHECK_OPTS)
	@echo "Compiling library with strict warnings..."
	$(CXX) $(ANALYSIS_CXXFLAGS) -c $(LIB_SRCS)
	@# 解析フラグの .o が既定構成と同名で残るのを防ぐ（CXXFLAGS は依存に載らない）。
	@# clean は使わない: cppcheck_report.xml / *.gcda まで消して CI の後続ステップを壊すため。
	@$(RM) $(notdir $(LIB_SRCS:.cpp=.o)) $(notdir $(LIB_SRCS:.cpp=.d))

# cppcheck の XML レポートをファイルに保存（サマリー生成用）。
# --error-exitcode=1 で所見があれば失敗させる（CI ゲート）。
# uninitMemberVarNoCtor は集約構造体・自動生成定義テーブル由来の誤検知なので抑制。
check-xml:
	@echo "Running cppcheck (XML output)..."
	cppcheck --xml --xml-version=2 --output-file=cppcheck_report.xml $(CPPCHECK_OPTS) 2> cppcheck_stderr.log
	@echo "cppcheck XML report saved to cppcheck_report.xml"

# 厳格コンパイルチェックのみ（check から cppcheck を除いた部分）
check-strict-compile:
	@echo "Compiling library with strict warnings..."
	$(CXX) $(ANALYSIS_CXXFLAGS) -c $(LIB_SRCS)
	@# -Warray-bounds / -Wstringop-* は最適化時だけ出るので、利用者の典型的な最適化レベルでも -Werror で通す。
	@for o in -O1 -O2 -Os; do \
		echo "Compiling library with strict warnings ($$o)..."; \
		$(CXX) $(ANALYSIS_CXXFLAGS) $$o -c $(LIB_SRCS) || exit 1; \
	done
	@# clean は使わない: cppcheck_report.xml / *.gcda まで消して CI の後続ステップを壊すため。
	@$(RM) $(notdir $(LIB_SRCS:.cpp=.o)) $(notdir $(LIB_SRCS:.cpp=.d))

# --- Coverage ---
# カバレッジ測定
coverage:
	@$(MAKE) clean
	@echo "Building with coverage instrumentation..."
	$(MAKE) CXXFLAGS="$(CXXFLAGS) $(COVERAGE_FLAGS)" $(TEST_BIN)
	@echo "Running tests with coverage..."
	$(RUN_PREFIX)$(TEST_BIN)
	@echo "----------------------------------------"
	gcovr . --filter=../src/ --exclude='.*test_.*\.cpp' --exclude='.*definition.*' --txt \
	      --json coverage_report.json --json-pretty --xml coverage.xml --xml-pretty
	@# instrumentation 付き .o が既定構成で再利用されるのを防ぐ。
	@$(MAKE) clean

# --- 動的確保ゼロ検証 (test-no-alloc) ---
# GNU ld の --wrap は未解決参照しか差し替えないため、ライブラリとテストを 1 つの実行ファイルにリンクする。
# --wrap はリンク時にしか効かないので、通常の run_tests とは別バイナリを使う。
# 別オブジェクトディレクトリ (.noalloc/) を使う（既定の .o と混在させると __real_* 未定義でリンクが落ちる）。
# CXXFLAGS_EXTRA は依存関係に載らないため、実行後は clean する（残った .noalloc/*.o が縮小構成のまま再利用されるのを避ける）。
# macOS の ld64 は --wrap を持たないためスキップする（uname -s は MinGW で MSYS_NT-* を返すので Darwin 判定で問題ない）。
NOALLOC_BIN = no_alloc_tests$(suffix $(TEST_BIN))
NOALLOC_TMP = .noalloc
NOALLOC_WRAP = -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=posix_memalign
NOALLOC_OBJS = $(addprefix $(NOALLOC_TMP)/,$(notdir $(LIB_SRCS:.cpp=.o))) $(NOALLOC_TMP)/test_no_alloc.o

ifeq ($(shell uname -s),Darwin)
test-no-alloc:
	@echo "test-no-alloc: SKIP — GNU ld (--wrap) is required; macOS ld64 cannot provide it."
else
test-no-alloc:
	$(MAKE) $(NOALLOC_BIN); b=$$?; if [ $$b -ne 0 ]; then $(MAKE) clean; exit $$b; fi; \
	./$(NOALLOC_BIN); t=$$?; $(MAKE) clean; exit $$t

$(NOALLOC_TMP):
	@mkdir -p $@

# ディレクトリは order-only にする（通常の prerequisite にすると mtime 変化で全 .o が毎回再ビルドされる）。
$(NOALLOC_BIN): $(NOALLOC_OBJS) | $(NOALLOC_TMP)
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) $^ -o $@ $(LDFLAGS) $(NOALLOC_WRAP)

$(NOALLOC_OBJS): | $(NOALLOC_TMP)

# テスト本体はサブディレクトリにあり VPATH（../src 配下）に無いためパターンルールでは解決できない。
# 明示ルールを置く。
$(NOALLOC_TMP)/test_no_alloc.o: integration/test_no_alloc.cpp
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) -c $< -o $@

$(NOALLOC_TMP)/%.o: %.cpp
	$(CXX) $(CXXFLAGS) $(CXXFLAGS_EXTRA) -c $< -o $@
endif
# --- AZARAC_ENABLE_* Macro Tests ---
# 全マクロ無効化でもコンパイルが通ることを検証する
MACRO_OFF_FLAGS = \
	-DAZARAC_ENABLE_EEW=0 -DAZARAC_ENABLE_HYPOCENTER=0 \
	-DAZARAC_ENABLE_SEISMIC=0 -DAZARAC_ENABLE_NANKAI=0 \
	-DAZARAC_ENABLE_TSUNAMI=0 -DAZARAC_ENABLE_NW_PAC_TSUNAMI=0 \
	-DAZARAC_ENABLE_VOLCANO=0 -DAZARAC_ENABLE_ASH_FALL=0 \
	-DAZARAC_ENABLE_WEATHER=0 -DAZARAC_ENABLE_FLOOD=0 \
	-DAZARAC_ENABLE_TYPHOON=0 -DAZARAC_ENABLE_MARINE=0 \
	-DAZARAC_ENABLE_DCX_CAMF=0 -DAZARAC_ENABLE_DEDUP=0 \
	-DAZARAC_TSUNAMI_NOTIFICATION_LABELS=0 \
	-UAZARAC_LANG_JA -UAZARAC_LANG_EN -DAZARAC_LANG_JA=0 -DAZARAC_LANG_EN=0 \
	-DAZARAC_NMEA_STRICT_SVID=2 -DAZARAC_NMEA_REJECT_NONZERO_PADDING=1

.PHONY: test-macro-compile test-macro-sizes

test-macro-compile:
	@echo "=== Compiling with ALL AZARAC_ENABLE_* macros disabled ==="
	@mkdir -p $(MACRO_TMP)
	@set -e; for f in $(LIB_SRCS); do bn=$$(basename $$f); $(CXX) $(CXXFLAGS) -Werror $(MACRO_OFF_FLAGS) -c $$f -o $(MACRO_TMP)/$$bn.o; done
	@rm -rf $(MACRO_TMP)
	@echo "===== SUCCESS: all macros disabled compilation passed ====="

MACRO_TMP = .macro_tmp
QZQSM_SRC = ../src/decoder/DecoderQzqsm.cpp
DCX_SRC   = ../src/decoder/DecoderDcx.cpp
JSON_SRC  = ../src/json/JsonSerializerQzqsm.cpp
JSON_DCX_SRC = ../src/json/JsonSerializerDcx.cpp

# ---- Macro size impact measurement (requires POSIX sh + size; Windows は MSYS sh 前提) ----
test-macro-sizes:
	@echo "=== AZARAC_ENABLE_* Macro Size Impact ==="
	@echo ""
	@echo "Building baseline (all macros ON)..."
	@mkdir -p $(MACRO_TMP)
	$(CXX) $(CXXFLAGS) -c $(QZQSM_SRC) -o $(MACRO_TMP)/bl_qzqsm.o
	$(CXX) $(CXXFLAGS) -c $(DCX_SRC) -o $(MACRO_TMP)/bl_dcx.o
	$(CXX) $(CXXFLAGS) -c $(JSON_SRC) -o $(MACRO_TMP)/bl_json.o
	$(CXX) $(CXXFLAGS) -c $(JSON_DCX_SRC) -o $(MACRO_TMP)/bl_json_dcx.o
	@echo ""
	@echo "=== Size report (.text bytes; host g++ -O0, relative comparison) ==="
	@echo "| Macro disabled | DecoderQzqsm | DecoderDcx | JsonSerQzqsm | JsonSerDcx |"
	@echo "|---------------|-------------|------------|-------------|-----------|"
	@BL_QZQSM=`size $(MACRO_TMP)/bl_qzqsm.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	BL_DCX=`size $(MACRO_TMP)/bl_dcx.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	BL_JSON=`size $(MACRO_TMP)/bl_json.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	BL_JSON_DCX=`size $(MACRO_TMP)/bl_json_dcx.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	printf "| %-14s | %-11s | %-10s | %-11s | %-9s |\n" "BASELINE (all ON)" "$$BL_QZQSM" "$$BL_DCX" "$$BL_JSON" "$$BL_JSON_DCX"; \
	set -e; \
	for m in EEW HYPOCENTER SEISMIC NANKAI TSUNAMI NW_PAC_TSUNAMI VOLCANO ASH_FALL WEATHER FLOOD TYPHOON MARINE; do \
		$(CXX) $(CXXFLAGS) -DAZARAC_ENABLE_$$m=0 -c $(QZQSM_SRC) -o $(MACRO_TMP)/$$m.o; \
		qz=`size $(MACRO_TMP)/$$m.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
		diff_qz=$$((BL_QZQSM - qz)); \
		$(CXX) $(CXXFLAGS) -DAZARAC_ENABLE_$$m=0 -c $(JSON_SRC) -o $(MACRO_TMP)/j$$m.o; \
		js=`size $(MACRO_TMP)/j$$m.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
		diff_js=$$((BL_JSON - js)); \
		printf "| %-14s | %-5s(-%4s) | %-10s | %-5s(-%5s) | %-9s |\n" "ENABLE_$${m}=0" "$$qz" "$$diff_qz" "---" "$$js" "$$diff_js" "---"; \
	done; \
	$(CXX) $(CXXFLAGS) -DAZARAC_ENABLE_DCX_CAMF=0 -c $(DCX_SRC) -o $(MACRO_TMP)/dcx_off.o; \
	$(CXX) $(CXXFLAGS) -DAZARAC_ENABLE_DCX_CAMF=0 -c $(JSON_DCX_SRC) -o $(MACRO_TMP)/json_dcx_off.o; \
	dcx=`size $(MACRO_TMP)/dcx_off.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	json_dcx=`size $(MACRO_TMP)/json_dcx_off.o 2>/dev/null | tail -1 | awk '{print $$1}'`; \
	diff_dcx=$$((BL_DCX - dcx)); \
	diff_json_dcx=$$((BL_JSON_DCX - json_dcx)); \
	printf "| %-14s | %-11s | %-5s(-%4s) | %-11s | %-5s(-%4s) |\n" "ENABLE_DCX_CAMF=0" "---" "$$dcx" "$$diff_dcx" "---" "$$json_dcx" "$$diff_json_dcx"
	@echo "|---------------|-------------|------------|-------------|-----------|"
	@echo "===== Measurement complete ====="
	@rm -rf $(MACRO_TMP)

# ---- Macro disable runtime tests (compile + run for each disabled macro) ----
# 各マクロを個別に無効化してビルド・実行し、無効化されたデコーダが
# 正しくエラー（unsupported_reason = DisabledAtCompileTime）を返すことを検証する。
# 全 13 マクロを個別にテストする（カバレッジ優先）。

MACRO_NAMES = EEW HYPOCENTER SEISMIC NANKAI TSUNAMI NW_PAC_TSUNAMI VOLCANO ASH_FALL WEATHER FLOOD TYPHOON MARINE DCX_CAMF

.PHONY: macro

# Individual macro disabled test: clean → rebuild with macro=0 → run
# 各マクロの無効化ビルドは独立して行う（clean → build → run）。POSIX sh 前提（Windows は MSYS sh）。
macro:
	@echo "=== AZARAC_ENABLE_* Macro Runtime Tests ==="
	@echo "Testing all $(words $(MACRO_NAMES)) macros individually..."
	@for m in $(MACRO_NAMES); do \
		echo ""; \
		echo "--- Testing AZARAC_ENABLE_$${m}=0 ---"; \
		$(MAKE) clean 2>$(DEVNULL); \
		$(MAKE) CXXFLAGS="$(CXXFLAGS) -DAZARAC_ENABLE_$${m}=0" run || exit 1; \
	done
	@$(MAKE) clean 2>$(DEVNULL)
	@echo "===== All macro runtime tests passed ====="

# Include dependency files
-include $(TEST_OBJS:.o=.d) $(LIB_OBJS:.o=.d) $(FUZZ_OBJS:.o=.d) $(DECODE_OBJS:.o=.d) $(DEDUP_REALDAY_OBJS:.o=.d)

clean:
	-@$(RM) *.o *.exe *.d *.gcno *.gcda cppcheck_report.xml cppcheck_stderr.log macro_sizes.txt time_irq_test $(NMEA_PROBE_BIN) $(UTF8_PROBE_BIN)
	-@$(RM) $(TEST_BIN) $(FUZZ_BIN) $(DECODE_BIN) $(DEDUP_REALDAY_BIN)
	-@$(RM) $(NOALLOC_BIN)
	-@rm -rf $(NOALLOC_TMP)
	-@$(RM) $(FUZZ_SAN_BIN)
	-@rm -rf $(FUZZ_SAN_TMP)
	-@$(RM) $(FUZZ_LF_BIN)
	-@rm -rf $(FUZZ_LF_TMP)
	-@$(RM) core/*.o core/*.d core/*.gcno core/*.gcda
	-@$(RM) decoder/*.o decoder/*.d decoder/*.gcno decoder/*.gcda
	-@$(RM) framer/*.o framer/*.d framer/*.gcno framer/*.gcda
	-@$(RM) json/*.o json/*.d json/*.gcno json/*.gcda
	-@$(RM) integration/*.o integration/*.d integration/*.gcno integration/*.gcda
	-@$(RM) data/*.o data/*.d data/*.gcno data/*.gcda
	-@$(RM) internal/*.o internal/*.d internal/*.gcno internal/*.gcda
	-@$(RM) fuzz/*.o fuzz/*.d fuzz/*.gcno fuzz/*.gcda
	-@$(RM) tools/*.o tools/*.d tools/*.gcno tools/*.gcda
	-@$(RM) scripts/*.o scripts/*.d scripts/*.gcno scripts/*.gcda
	-@$(RM) bench/*.o bench/*.cxxid bench/bench_dedup bench/bench_decode

# ---- PROGMEM stub (AVR branch semantics test on host) ----
# Compiles all tests with __AVR__ defined and a stub avr/pgmspace.h so the
# PROGMEM code paths (memcpy_P / pgm_read_dword) exercise on the host.
# AVR presets that conflict with test assumptions (BUFFERS=1) are neutralized:
# SLOTS/WAYS are pinned to values the capacity tests can read. These must match
# the AVR preset (64 x 8): the previous SLOTS=8 combined with the AVR WAYS=8
# produced SETS=1, so the tests exercised no associativity and no eviction at all.
# 実行後は clean する（-D 群が依存関係に載らず、残った .o が
# 既定構成の .o と混在して次の `make run` が再ビルドされない／混在リンクで
# 落ちるため）。実行行は `;` を含むため必ずシェル経由になり、シェルは cwd を
# 探索しないので `./` を明示する（RUN_PREFIX は空か `./` のため使わない）。
# ビルドとテスト実行は 1 シェルにまとめる（別レシピ行だと Make がビルド失敗で
# 中断し clean が走らないため）。ビルド失敗時は clean 後にその終了コードを、
# 成功時はテストの終了コードを返す。
pgm-stub:
	$(MAKE) clean
	$(MAKE) CXXFLAGS="-std=c++17 -Wall -Wextra -Istub -I../src -I. -DARDUINO=0 -DAZARAC_TESTING=1 -D__AVR__ -DAZARAC_AVR_STUB -DAZARAC_LANG_JA=1 -DAZARAC_LANG_EN=1 -DAZARAC_NANKAI_MAX_PAGES=63 -DAZARAC_NANKAI_BUFFERS=4 -DAZARAC_DEDUP_SLOTS=64 -DAZARAC_ENABLE_EEW=1 -DAZARAC_ENABLE_HYPOCENTER=1 -DAZARAC_ENABLE_SEISMIC=1 -DAZARAC_ENABLE_NANKAI=1 -DAZARAC_ENABLE_TSUNAMI=1 -DAZARAC_ENABLE_NW_PAC_TSUNAMI=1 -DAZARAC_ENABLE_VOLCANO=1 -DAZARAC_ENABLE_ASH_FALL=1 -DAZARAC_ENABLE_WEATHER=1 -DAZARAC_ENABLE_FLOOD=1 -DAZARAC_ENABLE_TYPHOON=1 -DAZARAC_ENABLE_MARINE=1 -DAZARAC_ENABLE_DCX_CAMF=1 -MMD -MP -g" $(TEST_BIN); b=$$?; if [ $$b -ne 0 ]; then $(MAKE) clean; exit $$b; fi; ./$(TEST_BIN); t=$$?; $(MAKE) clean; exit $$t

# ---- Arduino の割り込み状態テスト（ARDUINO=1、host 上で AVR 分岐） ----
# 通常のスイートは ARDUINO=0 なので、TimeFields.h の Arduino 分岐はコンパイルされない。
# このターゲットは __AVR__ と stub_arduino のヘッダでそれをコンパイルし、
# getMillis() が呼び出し側の SREG 状態を保存することを確認する。
test-time-irq:
	$(CXX) -std=c++17 -Wall -Wextra -Istub_arduino -I../src -DARDUINO=1 -D__AVR__ -DAZARAC_AVR_STUB internal/test_time_irq.cpp internal/test_time_irq_b.cpp -o time_irq_test
	./time_irq_test; t=$$?; $(RM) time_irq_test time_irq_test.exe; exit $$t

.PHONY: config-policies
config-policies:
	@set -e; for svid in 0 1 2; do for padding in 0 1; do \
		$(CXX) -std=c++17 -Wall -Wextra -Werror -I../src \
			-DAZARAC_NMEA_STRICT_SVID=$$svid -DAZARAC_NMEA_REJECT_NONZERO_PADDING=$$padding \
			tools/nmea_policy_probe.cpp ../src/framer/NmeaFramer.cpp -o nmea_policy_probe $(LDFLAGS); \
		./nmea_policy_probe; \
	done; done; $(RM) nmea_policy_probe nmea_policy_probe.exe
	@set -e; for flags in "" "-DAZARAC_ENABLE_DEDUP=0 -DAZARAC_DEDUP_SLOTS=0 -DAZARAC_DEDUP_WAYS=0"; do \
		$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -I../src -DARDUINO=0 $$flags \
			tools/dedup_policy_probe.cpp $(LIB_SRCS) -o dedup_policy_probe $(LDFLAGS); \
		./dedup_policy_probe; \
	done; $(RM) dedup_policy_probe dedup_policy_probe.exe
	@set -e; for flags in "-DAZARAC_DEDUP_SLOTS=524288" "-DAZARAC_DEDUP_SLOTS=2048 -DAZARAC_DEDUP_WAYS=256" \
		"-DAZARAC_DEDUP_SLOTS=0"; do \
		if $(CXX) -std=c++17 -I../src -DARDUINO=0 $$flags \
			-fsyntax-only tools/dedup_policy_probe.cpp 2>dedup_policy_error.log; then \
			echo "invalid dedup size unexpectedly compiled: $$flags"; exit 1; \
		fi; \
		$(PYTHON) -c "assert 'must be in 1..' in open('dedup_policy_error.log').read()"; \
	done; $(RM) dedup_policy_error.log; echo "dedup-policy: invalid sizes rejected"
	@set -e; for flags in "-DAZARAC_DEDUP_SLOTS=32768 -DAZARAC_DEDUP_WAYS=1+7" "-DAZARAC_DEDUP_SLOTS=448+64"; do \
		$(CXX) -std=c++17 -Wall -Wextra -Werror -I../src -DARDUINO=0 $$flags \
			-fsyntax-only tools/dedup_policy_probe.cpp; \
	done; echo "dedup-policy: expression-valued sizes accepted"
	@set -e; for arduino in 0 1; do for macros in 0 1; do \
		$(CXX) -std=c++17 -Wall -Wextra -Werror -Istub_arduino -I../src -DARDUINO=$$arduino \
			-DAZARAC_TEST_CORE_MACROS=$$macros -fsyntax-only tools/macro_restore_probe.cpp; \
	done; done; echo "macro-restore: OK"
	@set -e; for svid in -1 3; do \
		if $(CXX) -std=c++17 -I../src -DAZARAC_NMEA_STRICT_SVID=$$svid \
			-fsyntax-only tools/nmea_policy_probe.cpp 2>nmea_policy_error.log; then \
			echo "invalid SVID policy unexpectedly compiled"; exit 1; \
		fi; \
		$(PYTHON) -c "assert 'AZARAC_NMEA_STRICT_SVID must be' in open('nmea_policy_error.log').read()"; \
	done; $(RM) nmea_policy_error.log; echo "nmea-policy: invalid settings rejected"

.PHONY: utf8-trim
utf8-trim:
	@set -e; for flags in "" "-D__AVR__ -DAZARAC_AVR_STUB" "-D__AVR__ -DAZARAC_AVR_STUB -DFLASHEND=0xFFFF"; do \
		$(CXX) -std=c++17 -Wall -Wextra -Werror -O1 -Istub -I../src \
			-DAZARAC_FLASH_BUF_SIZE=64 $$flags tools/utf8_trim_probe.cpp -o utf8_trim_probe $(LDFLAGS); \
		./utf8_trim_probe; \
	done; $(RM) utf8_trim_probe utf8_trim_probe.exe
	@if $(CXX) -std=c++17 -I../src -DAZARAC_FLASH_BUF_SIZE=63 -c tools/utf8_trim_probe.cpp -o utf8_trim_probe.o 2>utf8_trim_error.log; then \
		echo "undersized FlashString buffer unexpectedly compiled"; exit 1; \
	fi
	@$(PYTHON) -c "assert 'AZARAC_FLASH_BUF_SIZE must be >= 64' in open('utf8_trim_error.log').read()"
	@$(RM) utf8_trim_probe.o utf8_trim_error.log
	@echo "utf8-trim: minimum buffer rejected"

ifeq ($(shell uname -s),Darwin)
CLOCK_IDLE_LDFLAGS = -Wl,-dead_strip
else
CLOCK_IDLE_LDFLAGS = -Wl,--gc-sections
endif

.PHONY: test-clock-idle
test-clock-idle:
	@set -e; for flags in "-D__AVR__ -DAZARAC_AVR_STUB" "-DESP32" "-DARDUINO_ARCH_ESP32"; do \
		$(CXX) -std=c++17 -Wall -Wextra -Istub_arduino -Istub -I../src -DAZARAC_TESTING=1 -DARDUINO=1 $$flags \
			-ffunction-sections -fdata-sections tools/clock_idle_probe.cpp ../src/Parser.cpp ../src/internal/Dedup.cpp \
			../src/framer/UbxFramer.cpp ../src/framer/NmeaFramer.cpp \
			$(CLOCK_IDLE_LDFLAGS) $(LDFLAGS) -o clock_idle_probe; \
		./clock_idle_probe; \
	done; $(RM) clock_idle_probe clock_idle_probe.exe

# 実規則セクション全体の条件の終わり（冒頭の並行 make 排他ロック参照）。
# NEED_LOCK が空 = ロック保持済みか対象外の目標のときだけここまでパースされる。
endif
