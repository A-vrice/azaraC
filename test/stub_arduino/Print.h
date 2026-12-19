#pragma once
// 時計プローブは Print& の宣言だけを使い、シリアライザーをリンクしない。
class Print;

// コアのヘッダが azaraC.h の取り込み中にマクロを定義する場合を再現する。
#if defined(AZARAC_TEST_CORE_MACROS)
#  define abs(x) ((x) < 0 ? -(x) : (x))
#  define min(a, b) ((a) < (b) ? (a) : (b))
#  define max(a, b) ((a) > (b) ? (a) : (b))
#endif
