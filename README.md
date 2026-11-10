# Nikaido

> **AI assistants:** Read [AGENTS.md](AGENTS.md) for repository-specific
> guidance before making changes.

Nikaido is a research workbench for developing and evaluating intraday and
swing trading ideas on CFD and spot market data. Use its web application to
organize and explore historical price and context data, run backtests, and
inspect results alongside execution, cost, and robustness assumptions. It is
a research tool, not a live-trading platform, broker connection, or signal
service. Bring your own historical data and instrument assumptions; see
[market support](docs/features/market-support.md) for current modeling limits.

## What it offers

- **Native one-shot backtests:** Laravel loads and validates the input snapshot,
  invokes the C++ runtime once, then persists and presents its completed
  results. C++ owns strategy evaluation, intrabar simulation, orders, fills,
  costs, capital, and result aggregation.
- **Native evaluation:** Monte Carlo simulation and other computationally
  intensive evaluation run in the C++ library through the versioned API.
- **Realistic execution assumptions:** Configure transaction fees and holding
  costs, slippage, limit orders, and partial fills for backtest simulations.
- **Research and evaluation:** Run single-pair or market-type backtests, then
  inspect results with performance metrics, chronological clusters, stress
  analysis, and Monte Carlo trade-sequence analysis.

The primary pair and timeframe drive the built-in strategy. The current
single-pair runtime receives primary candles, contract and execution
configuration, and optional cash flows; related-pair, news, and fundamental
datasets are not part of this runtime contract. Market-type backtests run each
pair separately rather than generating synchronized multi-asset decisions.
Robustness analyses explore assumptions and historical outcomes; they do not
prove future profitability.

Strategies are executed through the existing web backtest workflow; this
project does not provide a strategy-execution CLI. Laravel features and
adapters live in `laravel/app/`; strategy code and types live in `src/`.
Laravel infrastructure, web resources, tests, and framework storage live in
`laravel/`. Composer dependencies and the primary `.env` file remain at the
repository root.

```sh
composer install
php artisan nikaido:setup
npm --prefix laravel install
npm --prefix laravel run build
composer run dev
```

Administrative Artisan commands remain available from the root, for example:

```sh
php artisan test --compact
```

See [the documentation index](docs/README.md) for installation, configuration,
architecture, strategy development, and user guides.
