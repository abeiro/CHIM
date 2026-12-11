<?php

declare(strict_types=1);

namespace Chevo\Migrations;

use Doctrine\DBAL\Schema\Schema;
use Doctrine\Migrations\AbstractMigration;

/**
 * Creates the queue of outbound messages that the DLL retrieves by ID.
 */
final class Version20261027170000 extends AbstractMigration
{
    public function up(Schema $schema): void
    {
        $this->addSql(
            'CREATE TABLE public.core_message_queue ('
            . 'id BIGSERIAL NOT NULL, '
            . 'message_type TEXT NOT NULL, '
            . 'payload JSONB DEFAULT NULL, '
            . 'request_id TEXT NOT NULL, '
            . 'request_scope TEXT NOT NULL, '
            . 'request_created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL, '
            . 'created_at TIMESTAMP(6) WITH TIME ZONE NOT NULL DEFAULT CURRENT_TIMESTAMP, '
            . 'status TEXT NOT NULL DEFAULT \'pending\', '
            . 'completed_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'delivered_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'cancelled_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'expires_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'notified_at TIMESTAMP(6) WITH TIME ZONE DEFAULT NULL, '
            . 'notify_attempts INTEGER NOT NULL DEFAULT 0, '
            . 'last_error TEXT DEFAULT NULL, '
            . 'PRIMARY KEY (id), '
            . 'CONSTRAINT core_message_queue_status_check CHECK ('
            . 'status IN (\'pending\', \'completed\', \'delivered\', \'cancelled\', \'expired\')), '
            . 'CONSTRAINT core_message_queue_message_type_check CHECK ('
            . 'char_length(message_type) BETWEEN 1 AND 64), '
            . 'CONSTRAINT core_message_queue_request_id_check CHECK ('
            . 'char_length(request_id) BETWEEN 1 AND 64), '
            . 'CONSTRAINT core_message_queue_request_scope_check CHECK ('
            . 'char_length(request_scope) BETWEEN 1 AND 128), '
            // Pending work has no payload; completed and delivered messages hold a JSON object.
            . 'CONSTRAINT core_message_queue_payload_check CHECK ('
            . '(status = \'pending\' AND payload IS NULL) '
            . 'OR (status IN (\'completed\', \'delivered\') AND jsonb_typeof(payload) = \'object\') '
            . 'OR status IN (\'cancelled\', \'expired\')), '
            // completed_at is kept when a completed message is later cancelled or expires.
            . 'CONSTRAINT core_message_queue_completed_at_check CHECK ('
            . '(status IN (\'completed\', \'delivered\') AND completed_at IS NOT NULL) '
            . 'OR (status = \'pending\' AND completed_at IS NULL) '
            . 'OR status IN (\'cancelled\', \'expired\')), '
            . 'CONSTRAINT core_message_queue_delivered_at_check CHECK ('
            . '(status = \'delivered\') = (delivered_at IS NOT NULL)), '
            . 'CONSTRAINT core_message_queue_cancelled_at_check CHECK ('
            . '(status = \'cancelled\') = (cancelled_at IS NOT NULL)), '
            . 'CONSTRAINT core_message_queue_notify_attempts_check CHECK (notify_attempts >= 0)'
            . ')'
        );

        $this->addSql(
            'CREATE INDEX core_message_queue_status_idx '
            . 'ON public.core_message_queue (status, created_at, id)'
        );
        $this->addSql(
            'CREATE INDEX core_message_queue_request_idx '
            . 'ON public.core_message_queue (request_id, request_created_at)'
        );
        $this->addSql(
            'CREATE INDEX core_message_queue_scope_idx '
            . 'ON public.core_message_queue (request_scope, request_created_at)'
        );
    }

    public function down(Schema $schema): void
    {
        $this->addSql('DROP TABLE public.core_message_queue');
    }
}
