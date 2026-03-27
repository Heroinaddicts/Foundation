<?php

declare(strict_types=1);

$target = 'https://g.page/r/CXSV9nTCcBCaEAE/review';
?>
<!DOCTYPE html>
<html lang="zh-CN">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
    <title>Google Review iframe 测试</title>
    <style>
        * { box-sizing: border-box; }
        body {
            margin: 0;
            font-family: "Segoe UI", "Microsoft YaHei", sans-serif;
            background: #f6f7fb;
            color: #1f2430;
        }
        .shell {
            width: min(1200px, calc(100% - 32px));
            margin: 0 auto;
            padding: 24px 0 40px;
        }
        .card {
            background: #fff;
            border: 1px solid #e3e7ef;
            border-radius: 20px;
            padding: 20px;
            box-shadow: 0 16px 40px rgba(18, 29, 56, 0.08);
        }
        h1 {
            margin: 0 0 12px;
            font-size: 32px;
        }
        p {
            margin: 0 0 10px;
            line-height: 1.7;
            color: #5f687b;
        }
        code {
            display: block;
            margin-top: 12px;
            padding: 12px 14px;
            border-radius: 14px;
            background: #141923;
            color: #fff;
            word-break: break-all;
        }
        .frame-wrap {
            margin-top: 20px;
            overflow: hidden;
            border-radius: 18px;
            border: 1px solid #d7deeb;
            background: #fff;
        }
        iframe {
            display: block;
            width: 100%;
            height: 760px;
            border: 0;
            background: #fff;
        }
        .status {
            margin-top: 16px;
            padding: 14px 16px;
            border-radius: 14px;
            background: #fff5d9;
            color: #7a5a00;
            font-weight: 600;
        }
    </style>
</head>
<body>
    <main class="shell">
        <section class="card">
            <h1>Google Review iframe 测试</h1>
            <p>下面直接把客户的 Google Review 链接放进 iframe，不做任何包装。这个页面只用来验证能不能嵌入。</p>
            <code><?= htmlspecialchars($target, ENT_QUOTES, 'UTF-8') ?></code>
            <div class="status" id="status">等待 iframe 加载结果...</div>
            <div class="frame-wrap">
                <iframe
                    id="review-frame"
                    src="<?= htmlspecialchars($target, ENT_QUOTES, 'UTF-8') ?>"
                    loading="eager"
                    referrerpolicy="no-referrer"
                    title="Google Review iframe test"
                ></iframe>
            </div>
        </section>
    </main>

    <script>
        const status = document.getElementById("status");
        const frame = document.getElementById("review-frame");

        frame.addEventListener("load", () => {
            status.textContent = "iframe 触发了 load 事件。接下来要看里面是否真的可见，或者只是被浏览器拦截后的空白结果。";
            try {
                const href = frame.contentWindow.location.href;
                status.textContent += " 当前 iframe URL: " + href;
            } catch (error) {
                status.textContent += " 但由于跨域限制，父页面无法读取 iframe 内部内容。";
            }
        });

        frame.addEventListener("error", () => {
            status.textContent = "iframe 加载失败。";
        });
    </script>
</body>
</html>
