<?php

declare(strict_types=1);

namespace App\Feature\Backtest\Request;

use App\Feature\Backtest\Config\ConfiguredPairBacktestInput;
use App\Feature\Backtest\Config\PartialFillMode;
use App\Feature\Backtest\Config\SlippageMode;
use Illuminate\Foundation\Http\FormRequest;
use Illuminate\Validation\Rule;
use Illuminate\Validation\Validator;

class RunWorkbenchBacktestRequest extends FormRequest
{
    public function toConfiguredPairBacktestInput(): ConfiguredPairBacktestInput
    {
        return ConfiguredPairBacktestInput::fromArray($this->validated());
    }

    protected function prepareForValidation(): void
    {
        $from = $this->normalizeDateTime($this->input('from'));
        $to = $this->normalizeDateTime($this->input('to'));

        $this->merge([
            'test_type' => $this->input('test_type', 'specific_pair'),
            'capital_mode' => $this->input('test_type', 'specific_pair') === 'market_type'
                ? $this->input('capital_mode', 'shared')
                : null,
            'include_cash_flows' => $this->boolean('include_cash_flows'),
            'cpu_process_count' => $this->input(
                'cpu_process_count',
                config('backtest.cpu_process_count', 1),
            ),
            'use_fundamentals' => $this->boolean(
                'use_fundamentals',
                filter_var(config('backtest.use_fundamentals', false), FILTER_VALIDATE_BOOLEAN),
            ),
            'use_related_pairs' => $this->boolean(
                'use_related_pairs',
                filter_var(config('backtest.use_related_pairs', false), FILTER_VALIDATE_BOOLEAN),
            ),
            'from' => $from,
            'to' => $to,
            'active_from' => $this->boolean('full_day') ? false : $this->input('active_from'),
            'active_until' => $this->boolean('full_day') ? false : $this->input('active_until'),
        ]);
    }

    public function authorize(): bool
    {
        return true;
    }

    public function rules(): array
    {
        $dynamicSlippageEnabled = $this->boolean('slippage_enabled')
            && $this->input('slippage_mode', SlippageMode::Fixed->value) === SlippageMode::Dynamic->value;
        $randomSlippageEnabled = $this->boolean('slippage_enabled')
            && $this->input('slippage_mode', SlippageMode::Fixed->value) === SlippageMode::Random->value;
        $excludedPairExists = Rule::exists('market_pair', 'id');
        if ($this->input('market_type_id') !== 'all') {
            $excludedPairExists->where('market_type_id', $this->input('market_type_id'));
        }

        return [
            'test_type' => ['required', 'in:specific_pair,market_type'],
            'decision_mode' => ['prohibited'],
            'max_gross_leverage' => ['prohibited'],
            'market_pair_id' => ['required_if:test_type,specific_pair', 'nullable', 'integer', 'exists:market_pair,id'],
            'market_type_id' => [
                'required_if:test_type,market_type',
                'nullable',
                Rule::when(
                    $this->input('market_type_id') === 'all',
                    ['in:all'],
                    ['integer', 'exists:market_type,id'],
                ),
            ],
            'capital_mode' => ['required_if:test_type,market_type', 'nullable', 'in:shared,separate'],
            'excluded_pair_ids' => ['sometimes', 'array'],
            'excluded_pair_ids.*' => ['integer', 'distinct', $excludedPairExists],
            'timeframe_type_id' => ['required', 'integer', 'exists:timeframe_type,id'],
            'initial_capital' => ['required', 'numeric', 'gt:0', 'decimal:0,2'],
            'from' => ['required', 'date_format:Y-m-d H:i:s'],
            'to' => ['required', 'date_format:Y-m-d H:i:s', 'after_or_equal:from'],
            'active_from' => ['present', $this->activeTimeRule()],
            'active_until' => ['present', $this->activeTimeRule()],
            'full_day' => ['sometimes', 'boolean'],
            'excluded_days' => ['sometimes', 'array'],
            'excluded_days.*' => ['integer', 'between:1,7'],
            'slippage_enabled' => ['sometimes', 'boolean'],
            'slippage_mode' => ['sometimes', 'in:fixed,dynamic,random'],
            'slippage_direction' => ['sometimes', 'in:adverse_only,random'],
            'slippage_unit' => ['sometimes', 'in:pips'],
            'fixed_slippage' => ['sometimes', 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'slippage_pips' => ['sometimes', 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'slippage_pip_size' => ['nullable', 'numeric', 'gt:0'],
            'base_slippage' => [Rule::requiredIf($dynamicSlippageEnabled), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'volatility_factor' => [Rule::requiredIf($dynamicSlippageEnabled), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'volume_impact_factor' => [Rule::requiredIf($dynamicSlippageEnabled), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'spread_factor' => [Rule::requiredIf($dynamicSlippageEnabled), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'minimum_slippage' => [Rule::requiredIf($randomSlippageEnabled), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'maximum_slippage' => [
                Rule::requiredIf($dynamicSlippageEnabled || $randomSlippageEnabled),
                'nullable',
                'numeric',
                'gte:0',
                'max:1000000000',
            ],
            'distribution' => [Rule::requiredIf($randomSlippageEnabled), 'in:uniform,normal'],
            'mean' => [Rule::requiredIf($randomSlippageEnabled && $this->input('distribution') === 'normal'), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'standard_deviation' => [Rule::requiredIf($randomSlippageEnabled && $this->input('distribution') === 'normal'), 'nullable', 'numeric', 'gte:0', 'max:1000000000'],
            'random_seed' => ['nullable', 'integer', 'between:0,2147483647'],
            'partial_fill_enabled' => ['sometimes', 'boolean'],
            'partial_fill_mode' => ['sometimes', 'in:fixed,volume'],
            'partial_fill_ratio' => [
                Rule::requiredIf(
                    $this->boolean('partial_fill_enabled')
                    && $this->input('partial_fill_mode', PartialFillMode::Fixed->value) === PartialFillMode::Fixed->value,
                ),
                'nullable',
                'numeric',
                'gt:0',
                'lte:1',
            ],
            'max_participation_rate' => ['required_if:partial_fill_mode,volume', 'nullable', 'numeric', 'gte:0', 'lte:1'],
            'volume_source' => ['required_if:partial_fill_mode,volume', 'in:traded_volume'],
            'execution_volume_period' => ['required_if:partial_fill_mode,volume', 'in:candle'],
            'unfilled_order_policy' => ['sometimes', 'in:keep,cancel'],
            'trade_costs' => ['sometimes', 'array'],
            'trade_costs.enabled' => ['sometimes', 'boolean'],
            'include_cash_flows' => ['required', 'boolean'],
            'cpu_process_count' => ['required', 'integer', 'between:1,64'],
            'use_fundamentals' => ['required', 'boolean'],
            'use_related_pairs' => ['required', 'boolean'],
            ...$this->tradeCostRules(),
        ];
    }

    public function withValidator(Validator $validator): void
    {
        $validator->after(function (Validator $validator): void {
            $activeFrom = $this->input('active_from');
            $activeUntil = $this->input('active_until');

            if (($activeFrom === false) !== ($activeUntil === false)) {
                $validator->errors()->add(
                    'active_from',
                    'Both active time boundaries must be false for a full-day schedule.',
                );
            }

            $mode = $this->input('slippage_mode', SlippageMode::Fixed->value);
            if ($this->boolean('slippage_enabled') && $mode === SlippageMode::Fixed->value
                && $this->input('fixed_slippage', $this->input('slippage_pips')) === null) {
                $validator->errors()->add('fixed_slippage', 'Fixed slippage is required when fixed slippage is enabled.');
            }
            if ($mode === SlippageMode::Random->value
                && $this->input('minimum_slippage') !== null
                && $this->input('maximum_slippage') !== null
                && (float) $this->input('minimum_slippage') > (float) $this->input('maximum_slippage')) {
                $validator->errors()->add('minimum_slippage', 'Minimum slippage cannot exceed maximum slippage.');
            }
            if ($mode === SlippageMode::Random->value
                && $this->input('distribution') === 'normal'
                && $this->input('mean') !== null
                && $this->input('minimum_slippage') !== null
                && $this->input('maximum_slippage') !== null
                && ((float) $this->input('mean') < (float) $this->input('minimum_slippage')
                    || (float) $this->input('mean') > (float) $this->input('maximum_slippage'))) {
                $validator->errors()->add('mean', 'Normal slippage mean must be within its configured boundaries.');
            }

            if (filter_var($this->input('trade_costs.transaction_tax.enabled', false), FILTER_VALIDATE_BOOLEAN)
                && ! in_array($this->input('trade_costs.transaction_tax.applies_to'), ['both', 'entry', 'exit'], true)) {
                $validator->errors()->add(
                    'trade_costs.transaction_tax.applies_to',
                    'Choose whether the transaction tax applies to entry, exit, or both.',
                );
            }
            if ($this->boolean('trade_costs.enabled')
                && $this->boolean('trade_costs.borrow_fee.enabled')
                && $this->boolean('trade_costs.financing_fee.enabled')) {
                $validator->errors()->add(
                    'trade_costs.financing_fee.enabled',
                    'Choose either short borrow fee or overnight financing; both would duplicate holding costs.',
                );
            }
        });
    }

    private function normalizeDateTime(mixed $value): mixed
    {
        if (! is_string($value)) {
            return $value;
        }

        $value = str_replace('T', ' ', $value);

        return preg_match('/^\d{4}-\d{2}-\d{2} \d{2}:\d{2}$/', $value) === 1
            ? $value.':00'
            : $value;
    }

    private function activeTimeRule(): \Closure
    {
        return static function (string $attribute, mixed $value, \Closure $fail): void {
            if ($value !== false && (! is_string($value) || preg_match('/^(?:[01]\d|2[0-3]):[0-5]\d$/', $value) !== 1)) {
                $fail("The {$attribute} field must be a time in HH:MM format or false.");
            }
        };
    }

    /** @return array<string, array<int, mixed>> */
    private function tradeCostRules(): array
    {
        $rules = [];
        foreach ([
            'commission', 'exchange_fee', 'clearing_fee', 'regulatory_fee', 'transaction_tax',
        ] as $component) {
            $prefix = "trade_costs.{$component}";
            $rules["{$prefix}"] = ['sometimes', 'array'];
            $rules["{$prefix}.enabled"] = ['sometimes', 'boolean'];
            $rules["{$prefix}.applies_to"] = $component === 'transaction_tax'
                ? ["required_if:{$prefix}.enabled,1", 'nullable', 'in:both,entry,exit']
                : ['sometimes', 'in:both,entry,exit'];
            $rules["{$prefix}.method"] = [
                "required_if:{$prefix}.enabled,1",
                'nullable',
                'in:per_order,transaction_value_percent,per_quantity',
            ];
            $rules["{$prefix}.rate"] = [
                "required_if:{$prefix}.enabled,1",
                'nullable',
                'numeric',
                'gte:0',
                'max:1000000000',
            ];
        }
        foreach (['borrow_fee', 'financing_fee'] as $component) {
            $prefix = "trade_costs.{$component}";
            $rules["{$prefix}"] = ['sometimes', 'array'];
            $rules["{$prefix}.enabled"] = ['sometimes', 'boolean'];
            $rules["{$prefix}.applies_to"] = ['sometimes', 'in:both,entry,exit'];
            $rules["{$prefix}.method"] = ["required_if:{$prefix}.enabled,1", 'nullable', 'in:daily_notional_percent'];
            $rules["{$prefix}.rate"] = [
                "required_if:{$prefix}.enabled,1",
                'nullable',
                'numeric',
                'gte:0',
                'max:1000000000',
            ];
        }

        return $rules;
    }
}
