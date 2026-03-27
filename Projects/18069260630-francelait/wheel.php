<?php

declare(strict_types=1);

$config = require __DIR__ . '/api/config.php';
$cssVersion = (string) filemtime(__DIR__ . '/assets/css/styles.css');
$jsVersion = (string) filemtime(__DIR__ . '/assets/js/app.js');
$publicConfig = [
    'brand' => $config['brand']['name'],
    'reviewUrl' => $config['brand']['review_url'],
    'wheelUrl' => '/wheel.php',
    'demoMode' => (bool) $config['activity']['demo_mode'],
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
    <title><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> | Wheel</title>
    <meta name="description" content="Page de roue cadeau apres le retour depuis Google Avis.">
    <link rel="icon" type="image/svg+xml" href="/favicon.svg">
    <link rel="stylesheet" href="/assets/css/styles.css?v=<?= htmlspecialchars($cssVersion, ENT_QUOTES, 'UTF-8') ?>">
</head>
<body data-page="wheel">
    <div class="page-shell">
        <header class="hero hero--compact">
            <div class="hero__topbar">
                <div class="eyebrow">
                    <span>Etape finale</span>
                    <strong>Roue cadeau</strong>
                </div>
                <div class="brand-chip">
                    <span class="brand-chip__dot"></span>
                    <span><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?></span>
                </div>
            </div>

            <div class="hero__content hero__content--single">
                <div class="hero__copy">
                    <p class="section__eyebrow">Retour depuis Google Avis</p>
                    <h1><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?></h1>
                    <p>Vous etes de retour sur la page de jeu. Lancez maintenant la roue cadeau pour obtenir votre recompense.</p>
                    <div class="hero__actions">
                        <button class="button button--primary" type="button" data-jump-wheel>
                            Aller a la roue
                        </button>
                        <a class="button button--secondary" href="/" rel="noreferrer">
                            Revenir a l'accueil
                        </a>
                    </div>
                </div>
            </div>
        </header>

        <section class="section">
            <div class="section__header">
                <div>
                    <p class="section__eyebrow">Lots du jour</p>
                    <h2 class="section__title">Recompenses configurees pour la demo</h2>
                </div>
            </div>
            <div class="rewards-grid" data-rewards-grid></div>
        </section>

        <section class="section" id="wheel-section">
            <div class="section__header">
                <div>
                    <p class="section__eyebrow">Tirage</p>
                    <h2 class="section__title">Votre roue cadeau</h2>
                    <p class="section__summary">Le retour depuis Google peut amener directement sur cette page. Il ne reste plus qu a lancer le tirage.</p>
                </div>
            </div>

            <div class="wheel-layout">
                <div class="wheel-stage">
                    <div class="wheel-pointer" aria-hidden="true"></div>
                    <div class="wheel" data-wheel aria-label="Roue cadeau"></div>
                </div>

                <div class="panel-stack">
                    <div class="status-card">
                        <strong>Etat du tirage</strong>
                        <p data-spin-status>La roue est prete. Appuyez sur le bouton pour commencer.</p>
                    </div>

                    <button class="button button--primary" type="button" data-spin-button>
                        Tourner la roue
                    </button>

                    <div class="demo-card" data-demo-note hidden>
                        <strong>Mode demonstration</strong>
                        <p><?= htmlspecialchars($config['activity']['demo_note'], ENT_QUOTES, 'UTF-8') ?></p>
                        <div class="hero__actions">
                            <button class="button button--ghost" type="button" data-demo-reset hidden>
                                Reinitialiser la demo
                            </button>
                        </div>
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
                                Copier le code
                            </button>
                            <button class="button button--ghost" type="button" data-review-button>
                                Ouvrir Google Avis
                            </button>
                        </div>
                    </div>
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
