# Data Management

This guide covers the Workbench operations for adding, reviewing, editing, and
deleting market records, plus the supported import workflows. It does not
describe a CSV upload: the current application has no file-import UI or
command. For the candle fields and research-quality checks, see
[Market Data](market-data.md).

## Set up the records first

The dependency chain is:

1. Create a [market type](market-types-and-timeframes.md).
2. Create a market pair in that type.
3. Create a [timeframe](market-types-and-timeframes.md).
4. Add or import candles for the selected pair and timeframe.

Use the Workbench links **Market Types**, **Market Pairs**, **Timeframes**,
**Market Prices**, **Cash Flows**, and **Data Import** from the navigation. A new market-price
form cannot be submitted until at least one pair and timeframe exist. Details
about market type and timeframe edits/deletion are in the dedicated
[guide](market-types-and-timeframes.md).

The market-price resource routes are under `/workbench/market-prices`:

| Operation | Route |
|---|---|
| Browse | `GET /workbench/market-prices` |
| New form / create | `GET /workbench/market-prices/create`, then `POST /workbench/market-prices` |
| Inspect / edit | `GET /workbench/market-prices/{id}`, `GET /workbench/market-prices/{id}/edit` |
| Update / delete | `PUT` or `PATCH /workbench/market-prices/{id}`, `DELETE /workbench/market-prices/{id}` |

The Workbench posts standard HTML forms to these routes; they are not a
separate JSON CRUD API.

## Enter a candle manually

Open **Market Prices** (`/workbench/market-prices`) and select **Add market
price**. Choose the market pair and timeframe, enter the candle date/time,
and provide at least a general `close`. General `open`, `high`, and `low` are
optional in the form, as are all bid and ask fields and the legacy `price_at_8`.
The model will store the submitted values; it does not infer missing values.

The form accepts a timestamp displayed as `Y-m-d H:i` and normalizes it to
seconds, or `Y-m-d H:i:s`. Every supplied price must be numeric, greater than
zero, and have no more than six decimal places. Pair and timeframe IDs must
refer to existing records. The tuple `(pair, timeframe, timestamp)` must be
unique according to request validation. The form does not check general or
bid/ask OHLC high/low consistency; review values yourself before saving.

On success, the browser opens the created candle's detail page with a success
message. Validation errors redirect back to the form and display field errors.
No price is added when request validation fails.

## View, filter, and inspect records

The Market Prices table displays total matching records, timestamp, pair,
timeframe, general OHLC, and bid/ask close. Filter by pair, timeframe, both,
or neither; each filter must be a valid existing ID. Results are paginated at
25 rows per page, newest timestamp first with row ID as a tie-break, and
pagination preserves the filters.

Open a timestamp or choose **View** to inspect the record ID, general OHLC,
`price_at_8`, and bid/ask OHLC values. Choose **Edit** from the list or detail
view to load the same form prefilled with current values.

## Edit or delete a candle

The edit form uses the same required fields and validation as create. You may
change pair, timeframe, timestamp, and prices. The uniqueness check excludes
the current record, but rejects a timestamp already assigned to another
record for that pair and timeframe. A successful update redirects to the
record detail page. An invalid update redirects back with errors and leaves
the prior record unchanged.

Choose **Delete** from the list and confirm the browser prompt. The
`DELETE /workbench/market-prices/{marketPrice}` request deletes that one
record and redirects to the list with a success message. There is no
application-level dependency guard for a price row. Deleting or editing a
candle changes the input available to future backtests; it does not
automatically recalculate previously saved market-type results or reports.
Workbench Single pair and Multi pair runs persist their pair results; changing
candles does not rewrite previously saved runs. A non-persisted API result is
not a saved Workbench run.

## Feed price candles through the API

The Data Import page (`/workbench/data-import`) waits for a data sender; it
does not request or poll an external provider. The page presents two separate
receivers side by side. Use **Import market candles** for OHLCV data: choose a
pair and timeframe, then start the candle receiver. Its token accepts
`candles` at `/api/data-import/candles` and is bound to that pair/timeframe.
Use **Import economic/company observations** for CPI, GDP, revenue, EPS, and
other dated indicator values: choose a Fundamental entity. Its different token
accepts `observations` at `/api/data-import/fundamentals/observations` and is
bound to that entity, not a pair or timeframe.

Do not interchange these endpoints or tokens: candle requests use OHLC fields
and a `candles` array, while fundamental requests use `code`, observation
`datetime`, `released_at`, and `value` in an `observations` array. The page
labels each receiver, request example, token, and session table accordingly.
Both flows wait for an external sender; neither fetches nor polls providers.

The sender is responsible for retrieving its data, normalizing timestamps and
OHLC values, and including explicit `volume_type` when sending volume.
Nikaido accepts general OHLC and optional bid/ask OHLC; volume can be marked
`traded` or `tick`. Tick volume is never substituted for traded quantity.
See [Data ingestion and validation](../features/data-ingestion-and-validation.md)
for request limits, validation, authentication, and duplicate handling.

There is no built-in provider integration or CSV/Excel upload. For manual
correction or a small data set, use the Market Prices form.

## Record CFD contract adjustments

The **Contract Adjustments** page (`/workbench/cash-flows`) stores CFD dividend
adjustments against a market pair. These are contract-level credits/debits, not
ownership distributions from spot assets. Each event has a positive USD amount
per underlying unit, status, and optional announcement, ex-, record-, and
payment dates. Price data and money values must already be normalized to USD;
Nikaido does not convert currencies. `available_at` records when the
information became knowable, rather than assuming it was available from the
ex-date.

Events can be created, viewed, edited, deleted, and filtered by pair in the
Workbench. Market pairs with cash flow history cannot be deleted.

## Feed CFD contract adjustments through the API

On **Data Import**, start an adjustment receiver for one market pair. It has a
separate bearer token from the candle and fundamental receivers and accepts
`events` at `POST /api/data-import/cash-flows/events`. Stop the session when
finished; the token is then invalidated. The feed does not retrieve provider
data itself.

Example:

```json
{
  "events": [
    {
      "event_type": "dividend_adjustment",
      "amount_per_unit": 0.50,
      "announced_at": "2026-03-01 09:00:00",
      "available_at": "2026-03-01 09:00:00",
      "ex_date": "2026-03-20 00:00:00",
      "record_date": "2026-03-21 00:00:00",
      "payable_at": "2026-04-05 00:00:00",
      "status": "confirmed",
      "source": "provider",
      "external_id": "DIV-2026-001"
    }
  ]
}
```

Send 1–1,000 events per request. `event_type` must be
`dividend_adjustment`. Amounts must be positive USD per underlying unit with up
to 12 decimal places. Timestamps use `Y-m-d H:i:s`; `available_at` is required
and other dates are optional. Status is one of `announced`, `confirmed`,
`paid`, or `cancelled`. A stable `external_id`, unique within its pair, lets
repeated feed submissions update the same event; events without an ID are
matched by their event details when re-sent. No payout-currency field is
accepted. Contract adjustments can be enabled before running a backtest; the
option defaults to off. When enabled, the Rust backtest service loads confirmed
or paid events available by the run's point-in-time boundary and applies them
on the ex-date to a position held before that candle is processed. The built-in
strategy does not receive cash-flow data; the runtime owns accounting.
Long and short positions receive opposite adjustments.
The recognized amount is the per-underlying-unit
USD amount multiplied by the eligible normalized position quantity. Events
announced after the ex-date, cancelled events, and positions first opened on
the ex-date are not applied. Results report the net recognized adjustments
separately and include them in ending USD capital.

## Receive candle batches through the push API

On Data Import, select one pair and timeframe and choose **Start receiving**.
The application creates an active import session and displays a bearer token
once. Copy it immediately. A second active receiver session for the same pair
and timeframe is rejected. Stop the session from the Incoming sessions table
after sending; a stopped token can no longer be used. The page shows up to 10
recent sessions and all active sessions.

The receiver controls use `POST /workbench/data-import/incoming-sessions` to
start a session and
`POST /workbench/data-import/incoming-sessions/{sessionId}/stop` to stop it.
The incoming candle endpoint itself is separate from these browser forms.

Send `POST /api/data-import/candles` with these headers and a body such as:

```http
Authorization: Bearer <session-token>
Content-Type: application/json
```

```json
{
  "candles": [
    {
      "time": "2026-10-12 10:00:00",
      "open": 1.1025,
      "high": 1.1050,
      "low": 1.1010,
      "close": 1.1040,
      "bid_open": 1.1024,
      "ask_open": 1.1026
    }
  ]
}
```

Each request must include 1–1,000 candles. `time` is required, formatted
exactly `Y-m-d H:i:s`, and must be unique within that request. General OHLC
fields are all required and accept numeric values from 0 through
999999.999999. Bid/ask OHLC fields are individually optional and, when
provided, have the same numeric range. The receiver also rejects inconsistent
general OHLC (high below open/close/low or low above open/close/high). For a
bid or ask set it checks consistency only when all four OHLC values on that
side are non-null.

The API returns JSON `{"imported": N}` on success, where `N` counts candles
inserted or refreshed. The token is looked up by its SHA-256 hash and must
belong to an active session; an absent, unknown, or stopped token returns
401. Validation errors return 422 and identify invalid candle fields. The
endpoint is throttled to 120 requests per minute. The session fixes the pair
and timeframe, so clients cannot use its token to import into another
selection.

## Duplicate handling and consistency checks

Push submissions cannot repeat a timestamp within the same batch due to the
`distinct` validation. If a later request sends the same timestamp for the
same pair and timeframe, import updates that stored candle rather than adding
a second row.

The manual form rejects duplicate pair/timeframe/timestamp keys at validation
time. The database schema does not declare a composite unique constraint for
those fields, so other direct database writers are not protected by a
database-level uniqueness guarantee. Review existing records in Market Prices
before relying on uniqueness. Manual entry does not apply the push API's
complete OHLC-consistency checks.

None of the supported ingestion paths establishes that a feed is complete,
correctly adjusted, or suitable for a trading simulation. See
[Market Data](market-data.md) for time conventions, bid/ask use, and
pre-backtest validation.

## Programmatic operations and error diagnosis

The supported programmatic candle ingestion is the authenticated push
endpoint above. There is no public CRUD JSON API for market prices and no
bulk CSV/Excel import feature. Application developers can use the existing
`MarketPrice` model/repository in application code, but direct writes bypass
some request-level validation and should not be treated as a supported
end-user import workflow.

For a failed operation:

- Check Laravel validation messages on the returned Workbench form.
- For a 401 push response, check that the bearer token is copied exactly and
  its receiver session is still active.
- For a 422 push response, check timestamp format, batch size, numeric bounds,
  and high/low consistency.
- For missing records in a backtest, filter Market Prices by the exact pair
  and timeframe and compare the available timestamps with the requested
  period. Backtests do not synthesize gaps.

Useful checks are covered by
[DataImportFeatureTest](../../laravel/tests/Feature/DataImportFeatureTest.php) and
[Running tests](../getting-started/running-tests.md). The technical import
contract is in [Data ingestion and validation](../features/data-ingestion-and-validation.md);
record persistence and relationships are in
[Market data management](../features/market-data-management.md).
