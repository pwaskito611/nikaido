use super::tests::{config, point};
use super::{OpenPosition, event_capacity, process_cash_flows};
use crate::repo::market_data_snapshot::{
    Candle, CashFlow, CashFlowEventType, CashFlowStatus, MarketDataSnapshot,
    Money as SnapshotMoney, Price, Quantity as SnapshotQuantity, VolumeType,
};
use numerical::fixed_point::{Money, SCALE};

#[test]
fn unavailable_volume_has_zero_capacity_like_the_legacy_runtime() {
    let mut runtime_config = config();
    runtime_config.partial_fill_enabled = true;
    runtime_config.partial_fill_mode = super::PartialFillMode::Volume;

    assert!(matches!(
        event_capacity(point(Some(10 * SCALE), VolumeType::None), &runtime_config),
        Ok(Some(0))
    ));
}

#[test]
fn present_ex_date_at_unix_epoch_remains_eligible() {
    let mut runtime_config = config();
    runtime_config.include_cash_flows = true;
    let candle = Candle {
        open: Some(Price(100 * SCALE)),
        high: Some(Price(110 * SCALE)),
        low: Some(Price(90 * SCALE)),
        close: Some(Price(105 * SCALE)),
        bid_open: None,
        bid_high: None,
        bid_low: None,
        bid_close: None,
        ask_open: None,
        ask_high: None,
        ask_low: None,
        ask_close: None,
        volume: None,
        volume_type: VolumeType::None,
        timestamp: "1970-01-01 00:00:00.000011".to_string(),
        timestamp_micros: 11,
        id: 1,
    };
    let snapshot = MarketDataSnapshot {
        market_pair_id: 1,
        base: "AAA".to_string(),
        quote: "BBB".to_string(),
        timeframe_name: "test".to_string(),
        quantity_unit: "units".to_string(),
        contract_size: SCALE,
        tick_size: Price(SCALE),
        tick_value: SnapshotMoney(SCALE),
        minimum_quantity: SnapshotQuantity(1),
        quantity_step: SnapshotQuantity(1),
        initial_margin_rate: 0,
        candles: Vec::new(),
        cash_flows: vec![CashFlow {
            id: 7,
            event_type: CashFlowEventType::DividendAdjustment,
            status: CashFlowStatus::Confirmed,
            ex_date_timestamp_micros: 0,
            available_timestamp_micros: 0,
            amount_per_unit: SnapshotMoney(SCALE),
        }],
        strategy_cash_flows: Vec::new(),
        related_pairs: Vec::new(),
        fundamental_observations: Vec::new(),
        news_items: Vec::new(),
    };
    let position = OpenPosition {
        order_index: 0,
        signal: 1,
        entry_price: 100 * SCALE,
        stop_loss: None,
        take_profit: None,
        position_size: 2 * SCALE,
        requested_position_size: 2 * SCALE,
        remaining_entry_quantity: 0,
        remaining_position_size: 2 * SCALE,
        closed_position_size: 0,
        pnl_multiplier: SCALE,
        pending_exit: None,
        entry_decision_index: 0,
        charged_entry_costs: [false; 5],
        charged_exit_costs: [false; 5],
        entry_lots: Vec::new(),
        observations: super::OrderObservations::default(),
    };
    let mut processed = vec![false];
    let mut capital = Money::from_raw(1_000 * SCALE);
    let mut total = Money::ZERO;
    let mut events = Vec::new();

    process_cash_flows(
        &snapshot,
        &runtime_config,
        &candle,
        Some(&position),
        &mut processed,
        &mut capital,
        &mut total,
        &mut events,
    )
    .expect("cash flow with an epoch ex-date is valid");

    assert_eq!(capital.raw(), 1_002 * SCALE);
    assert_eq!(total.raw(), 2 * SCALE);
    assert_eq!(events.len(), 1);
    assert_eq!(processed.first(), Some(&true));
}
