(() => {
  const config = window.APP_CONFIG || {};
  const currentPage = document.body.dataset.page || "default";
  const prizes = config.prizes || [];
  const playerStorageKey = "sushi-fleur-demo-player-id";
  const wheelGrantKey = "sushi-fleur-wheel-granted";
  const reviewReturnKey = "sushi-fleur-review-return-until";

  const wheel = document.querySelector("[data-wheel]");
  const spinButton = document.querySelector("[data-spin-button]");
  const spinStatus = document.querySelector("[data-spin-status]");
  const resultCard = document.querySelector("[data-result-card]");
  const resultTitle = document.querySelector("[data-result-title]");
  const resultText = document.querySelector("[data-result-text]");
  const resultCode = document.querySelector("[data-result-code]");
  const resultHint = document.querySelector("[data-result-hint]");
  const copyButton = document.querySelector("[data-copy-button]");
  const rewardsGrid = document.querySelector("[data-rewards-grid]");
  const ratingButtons = document.querySelectorAll("[data-rating-value]");
  const feedbackModal = document.querySelector("[data-feedback-modal]");
  const feedbackForm = document.querySelector("[data-feedback-form]");
  const feedbackInput = document.querySelector("[data-feedback-input]");
  const feedbackStatus = document.querySelector("[data-feedback-status]");
  const feedbackSubmitButton = document.querySelector("[data-feedback-submit]");
  const feedbackCancelButtons = document.querySelectorAll("[data-feedback-cancel]");

  const state = {
    spinning: false,
    rotation: 0,
    pendingResult: null,
    selectedRating: 0,
  };

  function getPlayerId() {
    let current = localStorage.getItem(playerStorageKey);
    if (!current) {
      current = `player-${Math.random().toString(36).slice(2, 10)}${Date.now().toString(36)}`;
      localStorage.setItem(playerStorageKey, current);
    }
    return current;
  }

  function reviewReturnWindowMs() {
    const seconds = Number(config.reviewReturnWindowSeconds || 300);
    return Number.isFinite(seconds) && seconds > 0 ? seconds * 1000 : 300000;
  }

  function setReviewReturnWindow() {
    localStorage.setItem(reviewReturnKey, String(Date.now() + reviewReturnWindowMs()));
  }

  function clearReviewReturnWindow() {
    localStorage.removeItem(reviewReturnKey);
  }

  function hasActiveReviewReturnWindow() {
    const raw = Number(localStorage.getItem(reviewReturnKey) || 0);
    if (!Number.isFinite(raw) || raw <= 0) {
      localStorage.removeItem(reviewReturnKey);
      return false;
    }

    if (Date.now() > raw) {
      localStorage.removeItem(reviewReturnKey);
      return false;
    }

    return true;
  }

  function updateStatus(text) {
    if (spinStatus) {
      spinStatus.textContent = text;
    }
  }

  function grantWheelAccess() {
    sessionStorage.setItem(wheelGrantKey, "1");
  }

  function clearWheelAccess() {
    sessionStorage.removeItem(wheelGrantKey);
  }

  function redirectToWheel(reason) {
    if (!config.wheelUrl) {
      return;
    }

    grantWheelAccess();
    window.location.href = `${config.wheelUrl}?from=${encodeURIComponent(reason)}`;
  }

  function redirectToGameTest() {
    if (!config.gameTestUrl) {
      return;
    }

    setReviewReturnWindow();
    window.location.href = config.gameTestUrl;
  }

  function showFeedbackStatus(message) {
    if (!feedbackStatus) {
      return;
    }

    feedbackStatus.hidden = message === "";
    feedbackStatus.textContent = message;
  }

  function openFeedbackModal(rating) {
    if (!feedbackModal || !feedbackInput) {
      redirectToWheel("feedback");
      return;
    }

    state.selectedRating = rating;
    feedbackModal.hidden = false;
    document.body.classList.add("has-modal");
    feedbackInput.value = "";
    showFeedbackStatus("");
    window.requestAnimationFrame(() => {
      feedbackInput.focus();
    });
  }

  function closeFeedbackModal() {
    if (!feedbackModal) {
      return;
    }

    feedbackModal.hidden = true;
    document.body.classList.remove("has-modal");
    state.selectedRating = 0;
    showFeedbackStatus("");
    if (feedbackInput) {
      feedbackInput.value = "";
    }
  }

  async function submitFeedback(event) {
    event.preventDefault();

    if (state.selectedRating < 1 || state.selectedRating > 4) {
      closeFeedbackModal();
      return;
    }

    if (feedbackSubmitButton) {
      feedbackSubmitButton.disabled = true;
      feedbackSubmitButton.textContent = "Envoi...";
    }

    showFeedbackStatus("Envoi en cours...");

    try {
      if (config.feedbackEndpoint) {
        const response = await fetch(config.feedbackEndpoint, {
          method: "POST",
          headers: {
            "Content-Type": "application/json",
          },
          keepalive: true,
          body: JSON.stringify({
            playerId: getPlayerId(),
            rating: state.selectedRating,
            message: feedbackInput ? feedbackInput.value.trim() : "",
          }),
        });

        if (!response.ok) {
          throw new Error("feedback_request_failed");
        }
      }
    } catch (error) {
      console.error("Feedback submission failed.", error);
    } finally {
      if (feedbackSubmitButton) {
        feedbackSubmitButton.disabled = false;
        feedbackSubmitButton.textContent = "Envoyer";
      }
      redirectToWheel("feedback");
    }
  }

  function renderRewards() {
    if (!rewardsGrid) {
      return;
    }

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
    if (!wheel || prizes.length === 0) {
      return;
    }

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

  function highlightSpinButton() {
    if (!spinButton) {
      return;
    }

    spinButton.classList.add("is-pulsing");
    window.setTimeout(() => {
      spinButton.classList.remove("is-pulsing");
    }, 2200);
  }

  function showResult(result) {
    if (!resultCard) {
      return;
    }

    resultCard.hidden = false;
    resultTitle.textContent = result.prize.label;
    resultText.textContent = result.prize.description;
    resultCode.textContent = result.claimCode;
    resultHint.textContent = "Montrez ce code a notre equipe pour recuperer votre surprise.";
  }

  function hideResult() {
    if (!resultCard) {
      return;
    }

    resultCard.hidden = true;
    resultTitle.textContent = "";
    resultText.textContent = "";
    resultCode.textContent = "";
    resultHint.textContent = "";
  }

  async function runSpin() {
    if (!spinButton || !wheel || state.spinning || prizes.length === 0) {
      return;
    }

    hideResult();
    updateStatus("La roue tourne...");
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
      clearReviewReturnWindow();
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
        updateStatus("Code pret a presenter.");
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
          if (navigator.clipboard && window.isSecureContext) {
            await navigator.clipboard.writeText(code);
          } else {
            const helper = document.createElement("input");
            helper.type = "text";
            helper.value = code;
            helper.setAttribute("readonly", "readonly");
            helper.style.position = "fixed";
            helper.style.opacity = "0";
            helper.style.pointerEvents = "none";
            document.body.appendChild(helper);
            helper.focus();
            helper.select();
            helper.setSelectionRange(0, helper.value.length);
            const copied = document.execCommand("copy");
            document.body.removeChild(helper);
            if (!copied) {
              throw new Error("copy_failed");
            }
          }
          copyButton.textContent = "Code copie";
          window.setTimeout(() => {
            copyButton.textContent = "Copier";
          }, 1600);
        } catch (_error) {
          copyButton.textContent = "Code: " + code;
        }
      });
    }

    ratingButtons.forEach((button) => {
      button.addEventListener("click", () => {
        const rating = Number(button.dataset.ratingValue || 0);
        if (!rating) {
          return;
        }

        if (rating === 5) {
          redirectToGameTest();
          return;
        }

        openFeedbackModal(rating);
      });
    });

    feedbackCancelButtons.forEach((button) => {
      button.addEventListener("click", closeFeedbackModal);
    });

    if (feedbackForm) {
      feedbackForm.addEventListener("submit", submitFeedback);
    }

    if (feedbackInput) {
      feedbackInput.addEventListener("input", () => {
        showFeedbackStatus("");
      });
    }

    document.addEventListener("keydown", (event) => {
      if (event.key === "Escape" && feedbackModal && !feedbackModal.hidden) {
        closeFeedbackModal();
      }
    });
  }

  function initLandingState() {
    if (currentPage !== "landing") {
      return true;
    }

    if (hasActiveReviewReturnWindow()) {
      redirectToWheel("review-return");
      return false;
    }

    clearWheelAccess();
    return true;
  }

  function initWheelState() {
    if (currentPage !== "wheel") {
      return true;
    }

    const params = new URLSearchParams(window.location.search);
    const from = params.get("from");

    if (from === "feedback") {
      grantWheelAccess();
      updateStatus("Votre tirage est pret.");
      highlightSpinButton();
      return true;
    }

    if (from === "review-return") {
      grantWheelAccess();
      updateStatus("Merci pour votre avis. Votre tirage est pret.");
      highlightSpinButton();
      return true;
    }

    if (hasActiveReviewReturnWindow()) {
      grantWheelAccess();
      updateStatus("Merci pour votre avis. Votre tirage est pret.");
      highlightSpinButton();
      return true;
    }

    const granted = sessionStorage.getItem(wheelGrantKey) === "1";
    if (!granted) {
      window.location.replace("/");
      return false;
    }

    updateStatus("Touchez le bouton pour lancer.");
    return true;
  }

  if (currentPage === "wheel" && !initWheelState()) {
    return;
  }

  if (!initLandingState()) {
    return;
  }

  renderRewards();
  renderWheel();
  bindEvents();
})();
