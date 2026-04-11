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
];
?>
<!DOCTYPE html>
<html lang="fr">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
    <title><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?> | Avis</title>
    <meta name="description" content="Choisissez une note, laissez un message si besoin, puis accedez a la roue cadeau.">
    <link rel="icon" type="image/svg+xml" href="/favicon.svg">
    <link rel="stylesheet" href="/assets/css/styles.css?v=<?= htmlspecialchars($cssVersion, ENT_QUOTES, 'UTF-8') ?>">
</head>
<body data-page="landing">
    <div class="page-shell">
        <main class="hero hero--landing">
            <div class="hero__topbar hero__topbar--center">
                <div class="brand-chip brand-chip--landing">
                    <span class="brand-chip__dot"></span>
                    <span><?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?></span>
                </div>
            </div>

            <section class="landing-card" aria-labelledby="landing-title">
                <p class="landing-card__eyebrow">
                    <?= htmlspecialchars($config['brand']['tagline'], ENT_QUOTES, 'UTF-8') ?>
                </p>
                <h1 class="landing-card__title" id="landing-title">
                    <?= htmlspecialchars($config['activity']['title'], ENT_QUOTES, 'UTF-8') ?>
                </h1>

                <p class="landing-card__lede">
                    Merci pour votre visite chez <?= htmlspecialchars($config['brand']['name'], ENT_QUOTES, 'UTF-8') ?>.
                    Choisissez votre note pour continuer.
                </p>

                <div class="rating-card">
                    <p class="rating-card__title">Choisissez votre note</p>
                    <div class="star-rating" aria-label="Choisissez une note">
                        <?php for ($rating = 1; $rating <= 5; $rating++): ?>
                            <button
                                class="star-rating__button"
                                type="button"
                                data-rating-value="<?= $rating ?>"
                                aria-label="<?= $rating ?> <?= $rating > 1 ? 'etoiles' : 'etoile' ?>"
                            >
                                <span aria-hidden="true">&#9733;</span>
                            </button>
                        <?php endfor; ?>
                    </div>
                </div>

                <div class="landing-card__meta">
                    <span class="info-pill">
                        <?= htmlspecialchars($config['brand']['address'], ENT_QUOTES, 'UTF-8') ?>
                    </span>
                </div>

                <div class="landing-card__tags" aria-label="Specialites">
                    <?php foreach ($config['brand']['signature_items'] as $item): ?>
                        <span class="tag-chip"><?= htmlspecialchars($item, ENT_QUOTES, 'UTF-8') ?></span>
                    <?php endforeach; ?>
                </div>

                <ol class="landing-card__rules">
                    <?php foreach ($config['activity']['rules'] as $rule): ?>
                        <li><?= htmlspecialchars($rule, ENT_QUOTES, 'UTF-8') ?></li>
                    <?php endforeach; ?>
                </ol>
            </section>
        </main>
    </div>

    <div class="feedback-modal" data-feedback-modal hidden>
        <div class="feedback-modal__backdrop" data-feedback-cancel aria-hidden="true"></div>
        <section
            class="feedback-modal__panel"
            role="dialog"
            aria-modal="true"
            aria-labelledby="feedback-title"
        >
            <h2 class="feedback-modal__title" id="feedback-title">
                <?= htmlspecialchars($config['activity']['feedback_title'], ENT_QUOTES, 'UTF-8') ?>
            </h2>

            <form class="feedback-modal__form" data-feedback-form>
                <label class="sr-only" for="feedback-message">Votre message</label>
                <textarea
                    class="feedback-modal__input"
                    id="feedback-message"
                    data-feedback-input
                    placeholder="<?= htmlspecialchars($config['activity']['feedback_placeholder'], ENT_QUOTES, 'UTF-8') ?>"
                ></textarea>
                <p class="feedback-modal__status" data-feedback-status hidden></p>
                <div class="feedback-modal__actions">
                    <button class="button button--secondary" type="button" data-feedback-cancel>
                        <?= htmlspecialchars($config['activity']['feedback_cancel_label'], ENT_QUOTES, 'UTF-8') ?>
                    </button>
                    <button class="button button--primary" type="submit" data-feedback-submit>
                        <?= htmlspecialchars($config['activity']['feedback_submit_label'], ENT_QUOTES, 'UTF-8') ?>
                    </button>
                </div>
            </form>
        </section>
    </div>

    <script>
        window.APP_CONFIG = <?= json_encode($publicConfig, JSON_UNESCAPED_UNICODE | JSON_UNESCAPED_SLASHES) ?>;
    </script>
    <script src="/assets/js/app.js?v=<?= htmlspecialchars($jsVersion, ENT_QUOTES, 'UTF-8') ?>"></script>
</body>
</html>
