@extends('workbench.layout')

@section('title', 'Backtest history')

@section('content')
    <div class="page-heading">
        <div>
            <span class="eyebrow">RESEARCH / BACKTEST HISTORY</span>
            <h1>Backtest history</h1>
            <p>Review saved runs and their pair-level results.</p>
        </div>
        <div class="heading-actions">
            <a class="button button-secondary" href="{{ route('workbench.tests.create') }}">← New test</a>
            @if ($runs->total() > 0)
                <form method="POST" action="{{ route('workbench.tests.history.delete') }}" onsubmit="return confirm('Delete all backtest runs and their saved pair results? This cannot be undone.');">
                    @csrf
                    @method('DELETE')
                    <button class="button button-secondary" type="submit">Delete all history</button>
                </form>
            @endif
        </div>
    </div>

    @if (session('status'))
        <div class="notice notice-success">{{ session('status') }}</div>
    @endif

    <section class="data-panel results-panel">
        <div class="panel-top">
            <div><span class="eyebrow">SAVED RUNS</span><h2>Recent backtests</h2></div>
            <span class="record-count">{{ number_format($runs->total()) }} RUNS</span>
        </div>
        <div class="table-scroll">
            <table class="wide-table">
                <thead><tr><th>RUN</th><th>CATEGORY</th><th>PERIOD</th><th>PAIRS</th><th>STATUS</th><th>CREATED</th><th></th></tr></thead>
                <tbody>
                @forelse ($runs as $run)
                    <tr>
                        <td class="mono">#{{ $run->id }}</td>
                        <td>{{ $run->market_type_name }}</td>
                        <td class="mono">{{ $run->configuration['from'] ?? '—' }} — {{ $run->configuration['to'] ?? '—' }}</td>
                        <td class="mono">{{ number_format($run->pair_runs_count) }}</td>
                        <td><span class="type-tag">{{ strtoupper(str_replace('_', ' ', $run->status)) }}</span></td>
                        <td class="mono">{{ $run->created_at?->format('Y-m-d H:i:s') ?? '—' }}</td>
                        <td><a class="button button-secondary" href="{{ route('workbench.tests.market-type-runs.show', $run) }}">View ↗</a></td>
                    </tr>
                @empty
                    <tr><td colspan="7" class="empty-state"><strong>No backtest history</strong><p>Completed and queued runs will appear here.</p></td></tr>
                @endforelse
                </tbody>
            </table>
        </div>
        @if ($runs->hasPages())
            <div class="pagination-wrap">{{ $runs->links() }}</div>
        @endif
    </section>
@endsection
