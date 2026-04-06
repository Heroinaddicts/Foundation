<?php

declare(strict_types=1);

$scanUrl = 'http://51.77.158.6/';
$reviewUrl = 'https://g.page/r/CXSV9nTCcBCaEAE/review';
?>
<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
    <title>SUSHI FLEUR | 扫码演示</title>
    <style>
        :root {
            --bg: #fff6ef;
            --card: rgba(255, 255, 255, 0.85);
            --line: rgba(55, 36, 46, 0.12);
            --text: #37242e;
            --muted: #7a6472;
            --accent: #e15b72;
            --accent2: #f7c866;
        }

        * { box-sizing: border-box; }

        body {
            margin: 0;
            min-height: 100vh;
            font-family: "Segoe UI", "Microsoft YaHei", sans-serif;
            color: var(--text);
            background:
                radial-gradient(circle at top left, rgba(255,255,255,.92), transparent 28%),
                linear-gradient(180deg, #ffe7dc 0%, #fff4e8 44%, #fff9f4 100%);
        }

        .shell {
            width: min(1100px, calc(100% - 40px));
            margin: 0 auto;
            padding: 28px 0 40px;
        }

        .hero {
            display: grid;
            grid-template-columns: 420px minmax(0, 1fr);
            gap: 28px;
            align-items: center;
            padding: 28px;
            border-radius: 30px;
            background: linear-gradient(135deg, rgba(255,255,255,.7), rgba(255,249,241,.95));
            border: 1px solid var(--line);
            box-shadow: 0 24px 60px rgba(177, 95, 106, 0.16);
        }

        .qr-card {
            padding: 22px;
            border-radius: 26px;
            background: white;
            border: 1px solid rgba(225, 91, 114, 0.12);
            text-align: center;
        }

        .qr-card img {
            display: block;
            width: 100%;
            max-width: 360px;
            margin: 0 auto;
            border-radius: 18px;
        }

        .eyebrow {
            display: inline-block;
            margin-bottom: 12px;
            padding: 8px 12px;
            border-radius: 999px;
            background: rgba(225, 91, 114, 0.08);
            color: var(--accent);
            font-size: 14px;
            font-weight: 600;
        }

        h1 {
            margin: 0;
            font-size: clamp(36px, 5vw, 62px);
            line-height: .95;
        }

        p {
            line-height: 1.75;
            color: var(--muted);
        }

        .url-box {
            margin-top: 16px;
            padding: 14px 16px;
            border-radius: 18px;
            background: #352530;
            color: #fff;
            word-break: break-all;
            font-size: 18px;
        }

        .steps {
            margin-top: 22px;
            display: grid;
            gap: 12px;
        }

        .step {
            display: grid;
            grid-template-columns: 42px 1fr;
            gap: 14px;
            align-items: start;
            padding: 14px 16px;
            border-radius: 18px;
            background: rgba(255,255,255,.78);
            border: 1px solid var(--line);
        }

        .badge {
            display: grid;
            place-items: center;
            width: 42px;
            height: 42px;
            border-radius: 50%;
            background: linear-gradient(135deg, var(--accent), var(--accent2));
            color: #fff;
            font-weight: 700;
        }

        .actions {
            display: flex;
            flex-wrap: wrap;
            gap: 12px;
            margin-top: 20px;
        }

        .button {
            display: inline-flex;
            align-items: center;
            justify-content: center;
            min-height: 50px;
            padding: 0 18px;
            border-radius: 999px;
            text-decoration: none;
            border: 0;
            cursor: pointer;
            font: inherit;
        }

        .button--primary {
            background: linear-gradient(135deg, #2e55ef, #5f7fff);
            color: white;
        }

        .button--ghost {
            background: rgba(255,255,255,.8);
            color: var(--text);
            border: 1px solid var(--line);
        }

        .note {
            margin-top: 18px;
            padding: 14px 16px;
            border-radius: 18px;
            background: rgba(247, 200, 102, 0.18);
            color: #745019;
        }

        @media (max-width: 900px) {
            .hero {
                grid-template-columns: 1fr;
            }
        }
    </style>
</head>
<body>
    <main class="shell">
        <section class="hero">
            <div class="qr-card">
                <img src="/assets/qr/scan-entry.png" alt="扫码进入 SUSHI FLEUR 演示页">
                <div class="url-box"><?= htmlspecialchars($scanUrl, ENT_QUOTES, 'UTF-8') ?></div>
            </div>

            <div>
                <span class="eyebrow">录屏演示入口</span>
                <h1>SUSHI FLEUR<br>两次扫码流程</h1>
                <p>这页是给你录视频用的。电脑打开本页，手机第一次扫码进入评价引导页；点击 Google Review 后，5 分钟内第二次扫码会直接进入转盘页。</p>

                <div class="steps">
                    <div class="step">
                        <div class="badge">1</div>
                        <div>
                            <strong>电脑打开本页</strong>
                            <p>建议全屏显示二维码，方便手机镜头快速识别。</p>
                        </div>
                    </div>
                    <div class="step">
                        <div class="badge">2</div>
                        <div>
                            <strong>手机第一次扫码</strong>
                            <p>第一次扫码进入首页，点击 Google 按钮后会开启 5 分钟资格窗口。</p>
                        </div>
                    </div>
                    <div class="step">
                        <div class="badge">3</div>
                        <div>
                            <strong>5 分钟内第二次扫码</strong>
                            <p>第二次扫同一个码会直接打开转盘页，然后点击抽奖并展示中奖码。</p>
                        </div>
                    </div>
                </div>

                <div class="actions">
                    <a class="button button--primary" href="<?= htmlspecialchars($scanUrl, ENT_QUOTES, 'UTF-8') ?>" target="_blank" rel="noreferrer">
                        直接打开首扫页
                    </a>
                    <a class="button button--ghost" href="<?= htmlspecialchars($reviewUrl, ENT_QUOTES, 'UTF-8') ?>" target="_blank" rel="noreferrer">
                        打开 Google Review
                    </a>
                </div>

                <div class="note">
                    当前二维码指向服务器公网地址 <strong>51.77.158.6</strong>。只要站点在线，手机用 4G、5G 或店内 Wi‑Fi 都可以直接扫码访问。
                </div>
            </div>
        </section>
    </main>
</body>
</html>
