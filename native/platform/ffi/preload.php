<?php

declare(strict_types=1);

$projectRoot = dirname(__DIR__, 3);
FFI::load($projectRoot.'/native/output/nikaido_native_ffi.h');
require_once $projectRoot.'/laravel/app/Platform/Native/NativeKernel.php';
