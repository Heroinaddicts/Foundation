(() => {
  const config = window.APP_CONFIG || {};
  const currentPage = document.body.dataset.page || "default";
  const prizes = config.prizes || [];
  const playerStorageKey = "sushi-fleur-demo-player-id";
  const wheel = document.querySelector("[data-wheel]");
  const spinButton = document.querySelector("[data-spin-button]");
  const spinStatus = document.querySelector("[data-spin-status]");
  const resultCard = document.querySelector("[data-result-card]");
  const resultTitle = document.querySelector("[data-result-title]");
  const resultText = document.querySelector("[data-result-text]");
  const resultCode = document.querySelector("[data-result-code]");
  const resultHint = document.querySelector("[data-result-hint]");
  const copyButton = document.querySelector("[data-copy-button]");
  const demoResetButton = document.querySelector("[data-demo-reset]");
  const stepJumpButton = document.querySelector("[data-jump-wheel]");
  const reviewButtons = document.querySelectorAll("[data-review-button]");
  const rewardsGrid = document.querySelector("[data-rewards-grid]");
  const demoNote = document.querySelector("[data-demo-note]");
  const reviewAssist = document.querySelector("[data-review-assist]");
  const reviewAssistTitle = document.querySelector("[data-review-assist-title]");
  const reviewAssistText = document.querySelector("[data-review-assist-text]");
  const reviewReopenButton = document.querySelector("[data-review-reopen]");
  const returnWheelButton = document.querySelector("[data-return-wheel]");
  const reviewSessionKey = "sushi-fleur-review-started";

  const state = {
    spinning: false,
    rotation: 0,
    pendingResult: null,
    hasRedirectedToWheel: false,
  };

  function getPlayerId() {
    let current = localStorage.getItem(playerStorageKey);
    if (!current) {
      current = `player-${Math.random().toString(36).slice(2, 10)}${Date.now().toString(36)}`;
      localStorage.setItem(playerStorageKey, current);
    }
    return current;
  }

  function renderRewards() {
    rewardsGrid.innerHTML = "";
    prizes.forEach((prize) => {
      const card = document.createElement("article");
      card.className = "reward-card";
      card.innerHTML = `
        <span class="reward-card__swatch" style="--swatch:${prize.color};"></span>
        <div>
          <p class="reward-card__title">${prize.label}</p>
          <p class="reward-card__meta">${prize.description}</p>
        </div>
      `;
      rewardsGrid.appendChild(card);
    });
  }

  function renderWheel() {
    const segmentAngle = 360 / prizes.length;
    const gradient = prizes
      .map((prize, index) => {
        const start = index * segmentAngle;
        const end = (index + 1) * segmentAngle;
        return `${prize.color} ${start}deg ${end}deg`;
      })
      .join(", ");

    wheel.style.background = `conic-gradient(${gradient})`;
    wheel.innerHTML = '<div class="wheel__hub"></div>';

    prizes.forEach((prize, index) => {
      const angle = (index + 0.5) * segmentAngle;
      const radians = (angle - 90) * (Math.PI / 180);
      const radius = 34;
      const x = 50 + Math.cos(radians) * radius;
      const y = 50 + Math.sin(radians) * radius;
      const label = document.createElement("span");
      label.className = "wheel__label";
      label.style.left = `${x}%`;
      label.style.top = `${y}%`;
      label.textContent = prize.short;
      wheel.appendChild(label);
    });
  }

  function updateStatus(text) {
    spinStatus.textContent = text;
  }

  function highlightSpinButton() {
    if (!spinButton) {
      return;
    }
    spinButton.classList.add("is-pulsing");
    window.setTimeout(() => {
      spinButton.classList.remove("is-pulsing");
    }, 2200);
  }

  function showReviewAssist(stateName) {
    if (!reviewAssist) {
      return;
    }

    reviewAssist.hidden = false;
    reviewAssist.classList.toggle("is-returned", stateName === "returned");

    if (stateName === "opened") {
      reviewAssistTitle.textContent = "Google Avis est ouvert";
      reviewAssistText.textContent = "Laissez votre avis dans l'autre onglet, puis revenez ici et appuyez sur \"Je suis de retour\" pour continuer.";
      return;
    }

    if (stateName === "returned") {
      reviewAssistTitle.textContent = "Bon retour";
      reviewAssistText.textContent = "La page de jeu est toujours la. Descendez vers la roue et lancez votre tirage.";
    }
  }

  function markReturnedFromReview() {
    if (currentPage !== "wheel" && config.wheelUrl) {
      redirectToWheel();
      return;
    }

    showReviewAssist("returned");
    updateStatus("De retour depuis Google Avis. Vous pouvez maintenant lancer la roue.");
    document.querySelector("#wheel-section").scrollIntoView({
      behavior: "smooth",
      block: "start",
    });
    highlightSpinButton();
  }

  function openReviewFlow() {
    sessionStorage.setItem(reviewSessionKey, String(Date.now()));
    showReviewAssist("opened");
    updateStatus("Google Avis s'ouvre dans un nouvel onglet. Revenez ensuite ici.");

    const newWindow = window.open(config.reviewUrl, "_blank", "noopener,noreferrer");
    if (!newWindow) {
      updateStatus("Si aucun nouvel onglet ne s'ouvre, autorisez les popups puis reessayez.");
    }
  }

  function redirectToWheel() {
    if (state.hasRedirectedToWheel || !config.wheelUrl) {
      return;
    }

    state.hasRedirectedToWheel = true;
    sessionStorage.removeItem(reviewSessionKey);
    window.location.href = `${config.wheelUrl}?from=review`;
  }

  function showResult(result) {
    resultCard.hidden = false;
    resultTitle.textContent = result.prize.label;
    resultText.textContent = result.prize.description;
    resultCode.textContent = result.claimCode;
    resultHint.textContent = result.demoMode
      ? "Code de demonstration genere localement. Montrez-le a l equipe pour valider le parcours."
      : "Montrez ce code a l equipe pour verification.";
  }

  function hideResult() {
    resultCard.hidden = true;
    resultTitle.textContent = "";
    resultText.textContent = "";
    resultCode.textContent = "";
    resultHint.textContent = "";
  }

  async function runSpin() {
    if (!spinButton || !wheel) {
      return;
    }

    if (state.spinning) {
      return;
    }

    hideResult();
    updateStatus("Preparation du tirage...");
    spinButton.disabled = true;
    state.spinning = true;

    try {
      const response = await fetch("/api/spin.php", {
        method: "POST",
        headers: {
          "Content-Type": "application/json",
        },
        body: JSON.stringify({
          playerId: getPlayerId(),
        }),
      });

      const payload = await response.json();
      if (!response.ok || !payload.ok) {
        throw new Error(payload.message || "Le tirage a echoue.");
      }

      state.pendingResult = payload;
      updateStatus("La roue tourne...");

      const segmentAngle = 360 / prizes.length;
      const current = ((state.rotation % 360) + 360) % 360;
      const targetCenter = payload.prize.index * segmentAngle + segmentAngle / 2;
      const targetNormalized = (360 - targetCenter + 360) % 360;
      let delta = (targetNormalized - current + 360) % 360;
      if (delta < 220) {
        delta += 360;
      }

      state.rotation += 360 * 5 + delta;
      wheel.style.transform = `rotate(${state.rotation}deg)`;
    } catch (error) {
      state.spinning = false;
      spinButton.disabled = false;
      updateStatus(error.message);
    }
  }

  async function resetDemo() {
    if (!config.demoMode) {
      return;
    }

    updateStatus("Reinitialisation de la demo...");
    const response = await fetch("/api/reset.php", { method: "POST" });
    const payload = await response.json();
    if (!response.ok || !payload.ok) {
      updateStatus(payload.message || "Impossible de reinitialiser.");
      return;
    }

    state.rotation = 0;
    wheel.style.transition = "none";
    wheel.style.transform = "rotate(0deg)";
    void wheel.offsetWidth;
    wheel.style.transition = "";
    hideResult();
    updateStatus("Demo reinitialisee. Vous pouvez relancer la roue.");
    localStorage.removeItem(playerStorageKey);
    sessionStorage.removeItem(reviewSessionKey);
    if (reviewAssist) {
      reviewAssist.hidden = true;
      reviewAssist.classList.remove("is-returned");
    }
  }

  function bindEvents() {
    if (spinButton) {
      spinButton.addEventListener("click", runSpin);
    }

    if (wheel) {
      wheel.addEventListener("transitionend", () => {
        if (!state.pendingResult) {
          return;
        }

        showResult(state.pendingResult);
        updateStatus("Tirage termine. Le code est pret.");
        spinButton.disabled = false;
        state.spinning = false;
        state.pendingResult = null;
      });
    }

    if (copyButton) {
      copyButton.addEventListener("click", async () => {
        const code = resultCode.textContent.trim();
        if (!code) {
          return;
        }

        try {
          await navigator.clipboard.writeText(code);
          copyButton.textContent = "Code copie";
          window.setTimeout(() => {
            copyButton.textContent = "Copier le code";
          }, 1600);
        } catch (_error) {
          copyButton.textContent = "Copie impossible";
        }
      });
    }

    if (demoResetButton) {
      demoResetButton.addEventListener("click", resetDemo);
    }

    if (stepJumpButton) {
      stepJumpButton.addEventListener("click", () => {
        document.querySelector("#wheel-section").scrollIntoView({
          behavior: "smooth",
          block: "start",
        });
      });
    }

    reviewButtons.forEach((button) => {
      button.addEventListener("click", openReviewFlow);
    });

    if (reviewReopenButton) {
      reviewReopenButton.addEventListener("click", openReviewFlow);
    }

    if (returnWheelButton) {
      returnWheelButton.addEventListener("click", markReturnedFromReview);
    }

    window.addEventListener("focus", () => {
      if (sessionStorage.getItem(reviewSessionKey)) {
        if (currentPage === "wheel") {
          showReviewAssist("returned");
          return;
        }
        redirectToWheel();
      }
    });

    document.addEventListener("visibilitychange", () => {
      if (document.visibilityState === "visible" && sessionStorage.getItem(reviewSessionKey)) {
        if (currentPage === "wheel") {
          showReviewAssist("returned");
          return;
        }
        redirectToWheel();
      }
    });
  }

  function initDemoMode() {
    if (!config.demoMode) {
      return;
    }

    demoNote.hidden = false;
    if (demoResetButton) {
      demoResetButton.hidden = false;
    }
  }

  function initReviewFlowState() {
    if (sessionStorage.getItem(reviewSessionKey)) {
      if (currentPage === "wheel") {
        showReviewAssist("returned");
        return;
      }
      redirectToWheel();
    }
  }

  function initWheelReturnState() {
    if (currentPage !== "wheel") {
      return;
    }

    const params = new URLSearchParams(window.location.search);
    if (params.get("from") === "review") {
      updateStatus("Retour detecte depuis la page Google. Lancez maintenant la roue.");
      highlightSpinButton();
      document.querySelector("#wheel-section")?.scrollIntoView({
        behavior: "smooth",
        block: "start",
      });
    }
  }

  if (rewardsGrid) {
    renderRewards();
  }
  if (wheel) {
    renderWheel();
  }
  bindEvents();
  initDemoMode();
  initReviewFlowState();
  initWheelReturnState();
  if (spinStatus && currentPage !== "wheel") {
    updateStatus("Appuyez sur le bouton pour lancer une demonstration complete.");
  }
})();
