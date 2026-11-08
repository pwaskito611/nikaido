@extends('workbench.layout')

@section('title', $marketType->exists ? 'Edit category' : 'New category')

@section('content')
    <div class="page-heading">
        <div><span class="eyebrow">SPOT & CFD / CLASSIFICATION</span><h1>{{ $marketType->exists ? 'Edit category' : 'New category' }}</h1><p>Use categories to group spot and CFD instruments.</p></div>
        <a class="button button-secondary" href="{{ route('workbench.market-types.index') }}">← Back to list</a>
    </div>
    <form class="form-panel" method="POST" action="{{ $marketType->exists ? route('workbench.market-types.update', $marketType) : route('workbench.market-types.store') }}">
        @csrf
        @if ($marketType->exists) @method('PUT') @endif
        <div class="panel-top"><div><span class="eyebrow">TYPE DETAILS</span><h2>Classification</h2></div><span class="card-index">REQUIRED FIELDS *</span></div>
        <label class="field-label" for="name">Category name <span>*</span></label>
        <input class="text-input" id="name" name="name" value="{{ old('name', $marketType->name) }}" maxlength="50" placeholder="e.g. Forex, Commodity, Index" required autofocus>
        <div class="field-hint">Name must be unique and no longer than 50 characters.</div>
        @error('name')<div class="field-error">{{ $message }}</div>@enderror
        <div class="form-actions"><a class="button button-secondary" href="{{ route('workbench.market-types.index') }}">Cancel</a><button class="button button-primary" type="submit">{{ $marketType->exists ? 'Save changes' : 'Create category' }} <span>→</span></button></div>
    </form>
@endsection
