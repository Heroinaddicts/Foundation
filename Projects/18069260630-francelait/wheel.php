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
    'reviewReturnWindowSeconds' => (int) ($config['activity']['review_return_window_seconds'] ?? 300),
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
    <meta name="description" content="Tournez la roue cadeau de <?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> apres avoir laisse votre avis.">
    <link rel="icon" type="image/svg+xml" href="/favicon.svg">
    <link rel="stylesheet" href="/assets/css/styles.css?v=<?= htmlspecialchars($cssVersion, ENT_QUOTES, 'UTF-8') ?>">
</head>
<body data-page="wheel">
    <div class="page-shell">
        <section class="section section--wheel" id="wheel-section">
            <div class="wheel-layout">
                <div class="panel-stack panel-stack--wheel">
                    <button class="button button--primary button--spin" type="button" data-spin-button>
                        Tourner la roue
                    </button>

                    <div class="status-card status-card--compact">
                        <span class="status-card__dot" aria-hidden="true"></span>
                        <p data-spin-status>Appuyez sur le bouton pour commencer.</p>
                    </div>
                </div>

                <div class="wheel-stage">
                    <div class="wheel-pointer" aria-hidden="true"></div>
                    <div class="wheel" data-wheel aria-label="Roue cadeau"></div>
                </div>
            </div>
        </section>
    </div>

    <div class="prize-modal" data-result-card hidden>
        <div class="prize-modal__backdrop" data-result-close aria-hidden="true"></div>
        <section
            class="prize-modal__panel"
            role="dialog"
            aria-modal="true"
            aria-labelledby="prize-title"
        >
            <p class="prize-modal__celebration">F&eacute;licitations</p>
            <p class="prize-modal__subtitle">Vous avez gagn&eacute;!</p>
            <h2 class="prize-modal__prize" id="prize-title" data-result-title>Figurines de collection</h2>
            <p class="prize-modal__note">Veuillez bien vouloir pr&eacute;senter l'&eacute;cran de gain au personnel.</p>
        </section>
    </div>

    <script>
        window.APP_CONFIG = <?= json_encode($publicConfig, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) ?>;
    </script>
    <script src="/assets/js/app.js?v=<?= htmlspecialchars($jsVersion, ENT_QUOTES, 'UTF-8') ?>"></script>
</body>
</html>
