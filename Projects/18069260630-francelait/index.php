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
    <title><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> | Roulette gourmande</title>
    <meta name="description" content="Mini site mobile de demonstration pour QR code, avis Google et roue cadeau.">
    <link rel="icon" type="image/svg+xml" href="/favicon.svg">
    <link rel="stylesheet" href="/assets/css/styles.css?v=<?= htmlspecialchars($cssVersion, ENT_QUOTES, 'UTF-8') ?>">
</head>
<body data-page="landing">
    <div class="page-shell">
        <header class="hero">
            <div class="hero__topbar">
                <div class="eyebrow">
                    <span>Prototype local</span>
                    <strong>QR -> Avis Google -> Roulette</strong>
                </div>
                <div class="brand-chip">
                    <span class="brand-chip__dot"></span>
                    <span><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> · <?= htmlspecialchars($config['brand']['city'], ENT_QUOTES, 'UTF-8') ?></span>
                </div>
            </div>

            <div class="hero__content">
                <div class="hero__copy">
                    <p class="section__eyebrow"><?= htmlspecialchars($config['activity']['title'], ENT_QUOTES, 'UTF-8') ?></p>
                    <h1><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?></h1>
                    <p><?= htmlspecialchars($config['activity']['headline'], ENT_QUOTES, 'UTF-8') ?></p>
                    <p><?= htmlspecialchars($config['activity']['subheadline'], ENT_QUOTES, 'UTF-8') ?></p>
                    <div class="hero__actions">
                        <button
                            class="button button--primary"
                            type="button"
                            data-review-button
                        >
                            Donner un avis Google
                        </button>
                        <button class="button button--secondary" type="button" data-jump-wheel>
                            Lancer la roue
                        </button>
                    </div>
                    <p class="hero__microcopy">Google Avis s'ouvre dans un nouvel onglet pour que cette page reste disponible pendant tout le parcours.</p>
                    <div class="review-assist" data-review-assist hidden>
                        <strong data-review-assist-title>Retour vers la roue</strong>
                        <p data-review-assist-text>Ouvrez Google Avis, laissez votre avis, puis revenez sur cet onglet pour lancer la roue cadeau.</p>
                        <div class="review-assist__actions">
                            <button class="button button--ghost" type="button" data-review-reopen>
                                Rouvrir Google Avis
                            </button>
                            <button class="button button--secondary" type="button" data-return-wheel>
                                Je suis de retour
                            </button>
                        </div>
                    </div>
                </div>

                <aside class="hero__card">
                    <p class="hero__card-title">Parcours client recommande</p>
                    <div class="hero__steps">
                        <?php foreach ($config['activity']['rules'] as $index => $rule): ?>
                            <div class="hero__step">
                                <span class="hero__step-badge"><?= $index + 1 ?></span>
                                <p><?= htmlspecialchars($rule, ENT_QUOTES, 'UTF-8') ?></p>
                            </div>
                        <?php endforeach; ?>
                    </div>
                </aside>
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
                    <p class="section__eyebrow">Experience mobile</p>
                    <h2 class="section__title">Roue cadeau</h2>
                    <p class="section__summary">La page s ouvre sur mobile, envoie un tirage local via PHP, anime la roue puis genere un code de retrait a montrer au restaurant.</p>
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
                        <p data-spin-status>Chargement de la demonstration...</p>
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
                            <button
                                class="button button--ghost"
                                type="button"
                                data-review-button
                            >
                                Ouvrir Google Avis
                            </button>
                        </div>
                    </div>
                </div>
            </div>
        </section>

        <section class="section">
            <div class="section__header">
                <div>
                    <p class="section__eyebrow">Notes de production</p>
                    <h2 class="section__title">Ce qui est deja pret</h2>
                </div>
            </div>
            <ul class="rules-list">
                <li>Page mobile unique avec design adapte au style visuel Sushi Fleur.</li>
                <li>Ouverture du lien Google Review du client en un clic.</li>
                <li>Tirage anime avec resultat pilote par le serveur local PHP.</li>
                <li>Code de retrait genere localement pour visualiser le futur parcours de reclamation.</li>
            </ul>
            <p class="footer-note"><?= htmlspecialchars($config['activity']['disclaimer'], ENT_QUOTES, 'UTF-8') ?></p>
        </section>
    </div>

    <script>
        window.APP_CONFIG = <?= json_encode($publicConfig, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) ?>;
    </script>
    <script src="/assets/js/app.js?v=<?= htmlspecialchars($jsVersion, ENT_QUOTES, 'UTF-8') ?>"></script>
</body>
</html>
