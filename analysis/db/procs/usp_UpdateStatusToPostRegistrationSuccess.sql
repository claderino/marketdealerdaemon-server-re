-- ===========================================================
-- Title		:	usp_UpdateStatusToPostRegistrationSuccess
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	¹è¼Û ¼º°øÀ¸·Î Job Status¸¦ º¯°æ.
-- ===========================================================
CREATE PROCEDURE dbo.usp_UpdateStatusToPostRegistrationSuccess
(
	@DeliveryID		BIGINT,
	@ReceiptID		BIGINT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@DeliveryID, -1) <= 0
				OR	ISNULL(@ReceiptID, -1) <= 0	)
			RAISERROR(N'invalid parameter, deliveryId:0x%I64X, receiptId:0x%I64X', 16, @ERR_FAILURE, @DeliveryID, @ReceiptID);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			UPDATE	dbo.Delivery
			SET		JobStatus	= 6,		-- ÅÃ¹è µî·Ï ¼º°ø
					LastStatusUpdateTime = GETDATE(),
					ReceiptID	= @ReceiptID
			WHERE	DeliveryID	= @DeliveryID
			AND		JobStatus	= 5;		-- ´ãº¸ »èÁ¦ ¼º°ø
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such delivery, deliveryId:0x%I64X', 16, @ERR_FAILURE, @DeliveryID);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
