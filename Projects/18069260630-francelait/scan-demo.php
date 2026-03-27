<?php

declare(strict_types=1);

$scanUrl = 'http://172.16.0.32:8090/';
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
                <h1>SUSHI FLEUR<br>扫码流程</h1>
                <p>这页是给你录视频用的。电脑打开本页，手机直接扫码左侧二维码，就会进入本地活动页。随后你可以继续演示跳转 Google Review、返回页面、转盘抽奖和展示核销码。</p>

                <div class="steps">
                    <div class="step">
                        <div class="badge">1</div>
                        <div>
                            <strong>电脑打开这个页面</strong>
                            <p>建议全屏展示二维码，方便手机镜头快速识别。</p>
                        </div>
                    </div>
                    <div class="step">
                        <div class="badge">2</div>
                        <div>
                            <strong>手机扫一扫二维码</strong>
                            <p>二维码内容就是本机局域网地址：<?= htmlspecialchars($scanUrl, ENT_QUOTES, 'UTF-8') ?></p>
                        </div>
                    </div>
                    <div class="step">
                        <div class="badge">3</div>
                        <div>
                            <strong>进入活动页后继续完整流程</strong>
                            <p>点击 Google 留评按钮，再返回页面，点击转盘按钮，最后展示中奖码。</p>
                        </div>
                    </div>
                </div>

                <div class="actions">
                    <a class="button button--primary" href="<?= htmlspecialchars($scanUrl, ENT_QUOTES, 'UTF-8') ?>" target="_blank" rel="noreferrer">
                        直接打开活动页
                    </a>
                    <a class="button button--ghost" href="<?= htmlspecialchars($reviewUrl, ENT_QUOTES, 'UTF-8') ?>" target="_blank" rel="noreferrer">
                        打开 Google Review
                    </a>
                </div>

                <div class="note">
                    当前二维码指向本机局域网 IP。只要电脑 IP 还是 <strong>172.16.0.32</strong>，手机就能继续扫；如果电脑换网或 IP 变了，这张码需要重新生成。
                </div>
            </div>
        </section>
    </main>
</body>
</html>
