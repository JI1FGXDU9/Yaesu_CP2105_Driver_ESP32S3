# Yaesu_CP2105_Driver_ESP32S3

## Language

* [English README](README.md)
* 日本語（このページ）

ESP32-S3 用  
YAESU CAT通信向け  
カスタム CP2105 USB Host ドライバー

カスタム CP2105 USB Host ドライバーを使用した  
ESP32-S3 用スタンドアロン YAESU CAT通信システム

## 概要

このプロジェクトは、
ESP32-S3 用のカスタム CP2105 USB Host ドライバーを提供します。

Linux、Raspberry Pi、PC を必要とせず、
ESP32-S3 と YAESU 無線機間で
USB による直接 CAT 通信を実現します。

このドライバーは、
Silicon Labs 製 CP2105 USB-UART ブリッジデバイスを使用する
YAESU 無線機向けに開発されました。

また本プロジェクトは、
YAESU FTDX3000 のような
無線機内部に USB HUB を内蔵した構成にも対応しています。

システムは ESP32-S3 のみで動作する
完全スタンドアロン構成です。

---

## 特徴

* ESP32-S3 USB Host 対応
* カスタム CP2105 ドライバー実装
* YAESU CAT 通信対応
* 内蔵 USB HUB 対応（FTDX3000 対応）
* PC不要のスタンドアロン動作
* ESP-IDF ベース実装
* リアルタイム CAT コマンド処理

---

## 対応機種（動作確認済み）

* YAESU FT-891
* YAESU FTDX3000
（内部 USB HUB 対応）

---

## 応用アプリケーション例

### YAESU AT-300 Controller (ESP32-S3)

このリポジトリには、
Kenwood AT-300 オートアンテナチューナーを制御する
サンプルアプリケーションも含まれています。

AT-300 コントローラーは ESP32-S3 単体で動作し、
YAESU CAT 制御を使用して自動チューニングを行います。

### AT-300 動作フロー

1. 無線機の現在モードと出力を取得
2. モードを AM に変更
3. 出力を低出力へ変更（例：10W）
4. 送信開始（TX1）
5. TT 信号を監視しながらチューニング実行
6. チューニング完了後に送信停止（TX0）
7. 元のモードと出力へ復帰

---

## ファイル構成

### コアドライバー

`Yaesu_CP2105_driver_Ver0.0.2.cpp`

* USB Host 制御
* CP2105 制御
* CAT コマンド送受信
* 無線機状態取得
* HUB デバイス対応



---

### Linux カーネル参考ソースコード

`linux_kernel_reference/`

開発時に参考資料として使用したソースコードです：

* `cp210x.c`
* `hub.c`

これらのファイルは、
ESP32-S3 用ドライバー実装時に、
Linux USB Host および CP210x ドライバーの動作解析・調査のために使用しました。

---

## ESP-IDF 管理コンポーネント

本プロジェクトでは、
Espressif が提供する USB Host 関連ライブラリを含む
ESP-IDF 管理コンポーネントを使用しています。

managed_components ディレクトリは、
ESP-IDF により自動的にダウンロード可能なため、
本リポジトリには含まれていません。

一部のコンポーネントは、
CP2105 ドライバー実装時の
動作解析・調査のために使用しました。

---

### 応用アプリケーション

`AT300_Controller.cpp`

メインアプリケーション

* 初期化
* メインループ
* ステートマシン制御

`state_machine.cpp`

チューニング制御ロジック

* 状態遷移制御
* SW / TT 信号処理
* タイマー管理
* LCD 制御

`lcd.c / lcd.h`

LCD 表示制御

* I2C LCD 対応
* READY / TUNE / ERROR 表示

`board_pins.h / board_pins.cpp`

ハードウェア設定

* GPIO 割り当て
* 制御信号設定

---

## 開発環境

* ESP-IDF v5.5.x
* ESP32-S3
* Windows / Linux

---

## ビルド & 書き込み

プロジェクトディレクトリで
以下のコマンドを実行してください：

```bash
idf.py -p COM18 flash monitor
```

---

## 注意事項

* 無線機側で CAT 制御を有効にしてください
* ボーレート設定を一致させてください
* USB 通信には CP2105 を使用します
* チューニングは必ず低出力で実行されます

---

## 補足情報

本プロジェクトは、
Linux システムを使用せずに
ESP32-S3 単体で完全スタンドアロンの
YAESU CAT 制御を実現するために開発されました。

CP2105 ドライバーは、
ESP32-S3 USB Host 動作専用として実装されています。

---

## 参考ウェブページ

https://ji1fgx.com/260408.php

---

## ライセンス

本プロジェクトは MIT License のもとで公開されています。  
詳細は LICENSE ファイルを参照してください。

---

## 作者

JI1FGX/DU9  
Kouichi Ueno

