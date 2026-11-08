@extends('workbench.layout')

@section('title', 'Categories')

@section('content')
    <div class="page-heading">
        <div><span class="eyebrow">SPOT & CFD / CLASSIFICATION</span><h1>Categories</h1><p>Group spot and CFD instruments by market category.</p></div>
        <a class="button button-primary" href="{{ route('workbench.market-types.create') }}"><span>＋</span> Add category</a>
    </div>
    <div class="data-panel">
        <div class="panel-top"><div><span class="eyebrow">MARKET CONFIGURATION</span><h2>All categories</h2></div><span class="record-count">{{ $marketTypes->total() }} RECORDS</span></div>
        <div class="table-scroll">
            <table>
                <thead><tr><th>CATEGORY</th><th>PAIRS</th><th>ID</th><th class="align-right">ACTIONS</th></tr></thead>
                <tbody>
                @forelse ($marketTypes as $marketType)
                    <tr>
                        <td><a class="table-primary" href="{{ route('workbench.market-types.show', $marketType) }}">{{ $marketType->name }}</a><span class="table-meta">Instrument category</span></td>
                        <td><span class="count-pill">{{ $marketType->market_pairs_count }} pairs</span></td>
                        <td class="mono">CAT-{{ str_pad((string) $marketType->id, 4, '0', STR_PAD_LEFT) }}</td>
                        <td class="align-right actions">
                            <a href="{{ route('workbench.market-types.show', $marketType) }}">View</a>
                            <a href="{{ route('workbench.market-types.edit', $marketType) }}">Edit</a>
                            <form method="POST" action="{{ route('workbench.market-types.destroy', $marketType) }}" onsubmit="return confirm('Delete this category?')">@csrf @method('DELETE')<button class="link-danger" type="submit">Delete</button></form>
                        </td>
                    </tr>
                @empty
                    <tr><td colspan="4" class="empty-state"><span>◈</span><strong>No categories yet</strong><p>Create your first category to organize instruments.</p><a href="{{ route('workbench.market-types.create') }}">Add category →</a></td></tr>
                @endforelse
                </tbody>
            </table>
        </div>
        @if ($marketTypes->hasPages())<div class="pagination-wrap">{{ $marketTypes->links() }}</div>@endif
    </div>
@endsection
