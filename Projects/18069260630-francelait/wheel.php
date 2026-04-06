<?php

declare(strict_types=1);

$config = require __DIR__ . '/api/config.php';
$cssVersion = (string) filemtime(__DIR__ . '/assets/css/styles.css');
$jsVersion = (string) filemtime(__DIR__ . '/assets/js/app.js');
$publicConfig = [
    'brand' => $config['brand']['name'],
    'wheelUrl' => '/wheel.php',
    'gameTestUrl' => $config['links']['game_test_url'],
    'feedbackEndpoint' => '/api/feedback.php',
    'prizes' => array_map(
        static fn(array $prize): array => [
            'id' => $prize['id'],
            'label' => $prize['label'],
            'short' => $prize['short'],
            'description' => $prize['description'],
            'color' => $prize['color'],
        ],
        $config['prizes']
    ),
];
?>
<!DOCTYPE html>
<html lang="fr">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
    <title><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> | Roue cadeau</title>
    <meta name="description" content="Tournez la roue cadeau de Fuuki apres avoir laisse votre avis.">
    <link rel="icon" type="image/svg+xml" href="/favicon.svg">
    <link rel="stylesheet" href="/assets/css/styles.css?v=<?= htmlspecialchars($cssVersion, ENT_QUOTES, 'UTF-8') ?>">
</head>
<body data-page="wheel">
    <div class="page-shell">
        <header class="hero hero--compact hero--wheel">
            <div class="wheel-hero">
                <div class="wheel-hero__headline">
                    <div class="brand-chip">
                        <span class="brand-chip__dot"></span>
                        <span><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?></span>
                    </div>
                    <h1 class="wheel-hero__title">Tournez la roue</h1>
                </div>
                <div class="wheel-hero__copy">
                    <p class="wheel-hero__text">Appuyez et decouvrez votre surprise du jour.</p>
                </div>
            </div>
        </header>

        <section class="section section--wheel" id="wheel-section">
            <div class="wheel-layout">
                <div class="panel-stack panel-stack--wheel">
                    <button class="button button--primary button--spin" type="button" data-spin-button>
                        Tourner la roue
                    </button>

                    <p class="panel-stack__hint">Touchez le bouton pour lancer votre tirage.</p>

                    <div class="status-card status-card--compact">
                        <span class="status-card__dot" aria-hidden="true"></span>
                        <p data-spin-status>Appuyez sur le bouton pour commencer.</p>
                    </div>

                    <div class="result-card" data-result-card hidden>
                        <h3 data-result-title></h3>
                        <p data-result-text></p>
                        <div class="claim-code">
                            <span class="claim-code__label">Code a presenter</span>
                            <span class="claim-code__value" data-result-code></span>
                        </div>
                        <p data-result-hint></p>
                        <div class="result-card__actions">
                            <button class="button button--secondary" type="button" data-copy-button>
                                Copier
                            </button>
                        </div>
                    </div>
                </div>

                <div class="wheel-stage">
                    <div class="wheel-pointer" aria-hidden="true"></div>
                    <div class="wheel" data-wheel aria-label="Roue cadeau"></div>
                </div>
            </div>
        </section>
    </div>

    <script>
        window.APP_CONFIG = <?= json_encode($publicConfig, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) ?>;
    </script>
    <script src="/assets/js/app.js?v=<?= htmlspecialchars($jsVersion, ENT_QUOTES, 'UTF-8') ?>"></script>
</body>
</html>
