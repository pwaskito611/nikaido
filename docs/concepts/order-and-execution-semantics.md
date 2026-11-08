# Order and execution semantics

Nikaido turns Strategy decisions into orders evaluated at simulated intrabar
price points. The recorded order is a position-level history, not a broker order ledger: it
groups one entry intent with any entry fills, exit fills, costs, and remaining
position quantity.

This page summarizes the model. User procedures are in
[Orders and positions](../user-guide/orders-and-positions.md); detailed
implementation rules and examples are in [Order types](../features/order-types.md),
[Limit orders](../features/limit-orders.md), and
[Transaction costs](../features/transaction-costs.md).

## Signals, orders, and positions

The current strategy contract uses four signals:

- `Long` and `Short` request an entry with positive quantity, stop-loss, and
  take-profit prices. Without a limit price they create a market entry; with
  one they create a buy limit or sell limit respectively.
- `None` requests no action.
- `Close` requests an exit from the current position; it does not open a
  position in the opposite direction.

The single-pair process allows only one active order/position or pending
entry at a time. It does not add to or reverse an active position on another
entry signal. A position can contain multiple entry fills and partial exit
fills. It is closed only when its remaining position quantity reaches zero.
There is no automatic liquidation at the end of the selected window.

Entry decisions can be marked `pending`, `partially_filled`, `filled`, or
`cancelled` in decision history. A pending limit that never triggers remains
pending at the end of available data; it is not automatically expired. A
`Close` decision cancels an untriggered pending limit if that candle does not
trigger it. The serialized order record currently emits `entry_status:
"filled"` as a constant, so use the decision status and fill/remainder
quantities to understand actual progress.

## Price selection and triggers

The engine uses the current event's quote-side price when numeric and otherwise
falls back to its midpoint price. When a quote side is missing, it estimates
the spread from available bid/ask OHLC observations; that estimate is a
simulation assumption, not a reconstructed quote stream.

| Operation | Preferred quote and condition | General-price fallback |
|---|---|---|
| Long market entry | Current-point ask | Current-point midpoint |
| Short market entry | Current-point bid | Current-point midpoint |
| Long stop/target test | Current-point bid | Current-point midpoint |
| Short stop/target test | Current-point ask | Current-point midpoint |
| Buy limit trigger | Current-point ask `<= limit` | Current-point midpoint `<= limit` |
| Sell limit trigger | Current-point bid `>= limit` | Current-point midpoint `>= limit` |
| Long `Close` | Current-point bid | Current-point midpoint |
| Short `Close` | Current-point ask | Current-point midpoint |

When a limit triggers, a favorable Open-point price through the limit is used
for price improvement; otherwise the limit is the reference price. Slippage is
applied, but the final limit fill remains no worse than the specified limit.

Stop-loss and take-profit are exit conditions attached to the position, not
independent stop-entry or limit-exit order types. When a threshold is reached,
the engine uses the stop or target level as the exit reference, then applies
configured adverse slippage. The `Close` instruction uses the market-open
reference. The configured entry schedule gates strategy decisions, but
existing positions continue to be checked for price exits outside active
hours/days.

## Intrabar path, gaps, and fills

OHLC bars do not reveal the real order of prices within the candle. Nikaido
simulates bullish bars as `Open → Low → Midpoint → High → Close` and bearish
bars as `Open → High → Midpoint → Low → Close`; a doji follows the bullish
path. Each point is evaluated in sequence, so if both stop and target are
inside the candle range, the first one crossed on the assumed path takes
precedence. Strategy receives prior completed candles and the current point,
not future points. The five-point path and midpoint are deterministic
approximations, not recovered tick history.

The level-based stop/target fill does not model a gap-through fill at the
next available market price. A close at a stop or target can therefore differ
from how an actual order would execute during a gap.

Fixed slippage is a configured adverse price adjustment, not a volatility
model. Fixed partial fills use a configured fraction of requested quantity per
eligible attempt. The optional volume mode splits explicitly traded candle
volume equally across the five points, preserves the candle total, then applies
the participation rate to each point. Missing or untyped volume provides no
capacity; tick volume is rejected and never substituted. `keep` retries an
unfilled remainder at later points; `cancel` cancels an entry remainder at the
candle Close or an exit remainder at its event attempt. A cancelled exit
remainder leaves the remaining position open. Queue priority, order-book
depth, broker acceptance, and market impact are not modeled.

There is no general-purpose Workbench order ticket, independent stop-order
API, broker order state machine, expiry/time-in-force, or exchange rejection
workflow. Shared-capital allocation can reject a portfolio entry when its
available risk allocation is zero; this is a portfolio simulation outcome,
not a broker rejection.

For detailed transaction and holding-cost timing, refer to
[Fees and execution](../user-guide/fees-and-execution.md). For candle
semantics and data coverage, refer to [Market data](../user-guide/market-data.md).
The broader request and result lifecycle is diagrammed in
[Application flows](../architecture/application-flow.md).
