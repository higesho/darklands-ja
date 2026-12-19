# ダークランズ 日本語化プロジェクト

ダークランズ（Darklands）を日本語で遊べるようにする、非公式のファンメイド日本語化プロジェクトです。
Steam で販売されている版に対応しています。
開発元・販売元とは関係ありません。

- サイト（作品の紹介・入れ方）: https://higesho.github.io/darklands-ja/
- ダウンロード: [リリース](https://github.com/higesho/darklands-ja/releases)

## 作品一覧

| 作品 | 状態 | ダウンロード |
|---|---|---|
| ダークランズ（Darklands） | 公開中 | [Darklands_JP.zip](https://github.com/higesho/darklands-ja/releases/tag/darklands-v1.1) |

入れ方と外し方は、サイトをご覧ください。
パッチは、ゲームのファイルを書き換えません。配布物には原作のプログラムやデータは入っていません。

## ソース

`src/` は、日本語化 DLL（ゲームに同梱の DOSBox に置く `winmm.dll`）のソースです。Visual Studio 2022 の `build.bat` でビルドします（`build.bat test` は確認用の版）。

DLL は DOSBox の中の位置を固定値で持たず、起動時に `sigs.h` のパターンで探します。`sigs.h` は `mksig.py` が Steam 版・GOG 版・公式 0.74-3 の `dosbox.exe` から作ります。

## ご意見・誤訳の報告

誤訳や不自然な訳に気づいたら、Issues で教えてください。

## クレジット・権利

- Darklands の権利は原作の権利者にあります。ゲームの画像・文章の権利は原作の権利者にあります。
- 文字の表示には、東雲フォント 12 ドット・6x12 ドット（古川泰之 / efont、パブリックドメイン）と、美咲フォント（Copyright(C) 2002-2021 Num Kadoma）の美咲ゴシック第2を使っています。
