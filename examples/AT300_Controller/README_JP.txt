=========================================================
YAESU AT-300 Controller (ESP32-S3)
README_JP.txt
■ 概要
本ソフトウェアは、ESP32-S3をUSBホストとして使用し、
YAESU無線機をCAT制御することで、
Kenwood AT-300オートアンテナチューナーを
自動制御するためのプログラムです。
PCを使用せず、スタンドアロンで動作します。

■ 動作概要
1. 無線機の現在のモードと出力を取得
2. モードをAMに変更
3. 出力を低出力（例：10W）に設定
4. 送信開始（TX1）
5. TT信号を監視してチューニング
6. チューニング完了後、送信停止（TX0）
7. 元のモードと出力へ復帰

■ ファイル構成
AT300_Controller.cpp
メイン処理（app_main）
・初期化
・メインループ
・state_machine呼び出し

state_machine.cpp
チューニング制御ロジック本体
・状態遷移（IDLE / REQUEST / TUNING / HOLD / ERROR）
・SW / TT入力処理
・タイマー管理
・LCD表示制御
state_machine.h
state_machineの関数宣言

Yaesu_CP2105_driver_Ver0.0.2.cpp
YAESU CAT通信ドライバー
・USB Host制御
・CP2105制御（自作ドライバー）
・CATコマンド送受信
・無線機状態取得（MODE / POWER）

board_pins.h / board_pins.cpp / board_pins.c
ハードウェア設定
・GPIOピン定義
・SW / TT / TS / DISP など

lcd.c / lcd.h
LCD表示制御
・I2C LCD (例：1602)制御
・状態表示（READY / TUNE / ERROR）

CMakeLists.txt
ESP-IDF用ビルド設定
idf_component.yml
コンポーネント設定ファイル

■ 開発環境
・ESP-IDF v5.5.x
・ESP32-S3
・Windows / Linux

■ コンパイル・書き込み方法
プロジェクトディレクトリで以下を実行します。
idf.py -p COM18 flash monitor

■ コマンド説明
idf.py
ESP-IDFのビルドツール
-p COM18
書き込みポート指定
（環境に応じて変更してください）
flash
コンパイル + 書き込み
monitor
シリアルモニタ起動
ログ表示（デバッグ用）

■ 注意事項
・無線機のCAT設定を有効にしてください
・通信速度（例：38400bps）を一致させてください
・USB接続はCP2105経由で行われます
・チューニング時は必ず低出力で実行されます

■ 対応機種（確認済）
・YAESU FT-891
・YAESU FTDX3000（内蔵USB HUB対応）

■ 特記事項
本ソフトウェアはESP32-S3単体で動作する
完全スタンドアロン型の制御システムです。
USB Host + CP2105 + CAT制御 + 状態機械を組み合わせた
構成となっています。

■ ライセンス
MIT License

Copyright (c) 2026 JI1FGX / DU9

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software...

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND...

■ 作成者
JI1FGX / DU9　
上野浩一

